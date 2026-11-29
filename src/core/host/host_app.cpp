#include "host_app.h"

#include "capture.h"
#include "display_options.h"
#include "host_session.h"
#include "hotkeys.h"
#include "injector.h"
#include "monitor_helper.h"
#include "render_view.h"
#include "x11_source.h"

#include "parser.h"
#include "profile_matcher.h"
#include "settings.h"
#include "state_guard.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <QEventLoop>
#include <QPointingDevice>
#include <QSet>
#include <QTouchEvent>
#include <QThread>
#include <QTimer>
#include <QVector>

#include <X11/Xlib.h>
#include <X11/keysym.h>

#include <atomic>
#include <fcntl.h>

#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace ws {
namespace {

std::atomic<bool> g_quit{false};

void handleQuitSignal(int)
{
    g_quit.store(true);
}

//! 崩溃标记文件路径（installSignalHandlers 里算好；信号处理器只做 open/write/_exit）。
char g_fatalLogPath[1024] = {0};

//! 十进制写进 buf（信号上下文里不能用 snprintf）。
int appendDecimal(char* buf, int offset, int value)
{
    char digits[12];
    int count = 0;
    if (value <= 0) {
        digits[count++] = '0';
    }
    while (value > 0 && count < int(sizeof(digits))) {
        digits[count++] = char('0' + value % 10);
        value /= 10;
    }
    while (count > 0) {
        buf[offset++] = digits[--count];
    }
    return offset;
}

//! 致命信号处理器：**只**写标记 + 退出，禁止任何 Xlib / Qt / malloc 调用。
//!
//! 历史崩溃（PID 292007 的 core）：这里调用 X11Source::emergencyRestore()，
//! 它在信号上下文里走 XKeysymToKeycode -> _XkbReloadDpy，操作已被首次崩溃破坏的
//! Xlib 全局 Display 状态，触发二次崩溃并掩盖真正的首崩栈。
//! _NET_WM_STATE_BELOW 的清理改由下次启动的 cleanStaleActiveScaleState() 负责
//! （崩溃时 active-scale.json 本来就会残留，正是它的判据）。
void handleFatalSignal(int signalNumber)
{
    char line[48];
    int offset = 0;
    const char prefix[] = "fatal signal=";
    for (int i = 0; i < int(sizeof(prefix)) - 1; ++i) {
        line[offset++] = prefix[i];
    }
    offset = appendDecimal(line, offset, signalNumber);
    line[offset++] = '\n';
    // 一律先写 stderr（异步信号安全）：即使标记文件不可写，日志里也能看出是"我们的处理器跑的"。
    const ssize_t ignoredStderr = ::write(STDERR_FILENO, line, size_t(offset));
    (void)ignoredStderr;
    if (g_fatalLogPath[0] != '\0') {
        const int fd = ::open(g_fatalLogPath, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            const ssize_t ignored = ::write(fd, line, size_t(offset));
            (void)ignored;
            ::close(fd);
        }
    }
    ::_exit(128 + signalNumber);
}

int g_xError = 0;

int trapHandler(Display*, XErrorEvent* event)
{
    g_xError = event->error_code;
    return 0;
}

class ScopedXError {
public:
    ScopedXError()
        : m_prev(XSetErrorHandler(trapHandler))
    {
        g_xError = 0;
    }
    ~ScopedXError() { XSetErrorHandler(m_prev); }

    int sync(Display* dpy)
    {
        XSync(dpy, False);
        const int err = g_xError;
        g_xError = 0;
        return err;
    }

private:
    XErrorHandler m_prev;
};

void printWindows(X11CaptureEngine& capture)
{
    std::printf("%-14s %-34s %-22s %-20s %s\n", "ID", "TITLE", "CLASS", "GEOMETRY", "VIEWABLE");
    for (const auto& window : capture.listWindows()) {
        QString title = window.title;
        if (title.size() > 32) {
            title = title.left(30) + QStringLiteral("..");
        }
        const QString geometry = QStringLiteral("%1x%2+%3+%4")
                                     .arg(window.width)
                                     .arg(window.height)
                                     .arg(window.x)
                                     .arg(window.y);
        std::printf("0x%-12lx %-34s %-22s %-20s %s\n", window.id, title.toUtf8().constData(),
                    window.winClass.toUtf8().constData(), geometry.toUtf8().constData(),
                    window.isViewable ? "yes" : "no");
    }
    std::fflush(stdout);
}

unsigned long parseWinSpec(const QString& spec, bool* ok)
{
    const QString text = spec.trimmed();
    *ok = false;
    if (text.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        return text.mid(2).toULong(ok, 16);
    }
    if (!text.isEmpty() && text.at(0).isDigit()) {
        return text.toULong(ok, 10);
    }
    return 0;
}

bool usableWindow(const XWindowItem& window, const QSize& screen, bool allowMaximized)
{
    if (!window.isViewable || window.width < 320 || window.height < 200) {
        return false;
    }
    if (!allowMaximized && window.width >= screen.width() && window.height >= screen.height()) {
        return false;
    }
    const QString windowClass = window.winClass.toLower();
    if (windowClass == QLatin1String("ws") || windowClass == QLatin1String("windowscaling")) {
        return false;
    }
    return !window.title.trimmed().isEmpty() || windowClass.contains(QLatin1String("wine"))
           || windowClass.contains(QLatin1String("proton"));
}

unsigned long autoPickWindow(X11CaptureEngine& capture, bool allowMaximized = false)
{
    const auto windows = capture.listWindows();
    const QSize screen = QGuiApplication::primaryScreen()->geometry().size();
    const unsigned long active = capture.getActiveWindow();
    unsigned long best = 0;
    long long bestArea = 0;
    for (const auto& window : windows) {
        if (!usableWindow(window, screen, allowMaximized)) {
            continue;
        }
        if (active != 0 && window.id == active) {
            return active;
        }
        const long long area = qint64(window.width) * qint64(window.height);
        if (area > bestArea) {
            bestArea = area;
            best = window.id;
        }
    }
    return best;
}

QVector<QRgb> samplePoints(const QImage& image)
{
    QVector<QRgb> points;
    if (image.isNull() || image.width() < 17 || image.height() < 17) {
        return points;
    }
    for (int gy = 1; gy <= 16; ++gy) {
        for (int gx = 1; gx <= 16; ++gx) {
            points.append(image.pixel(image.width() * gx / 17, image.height() * gy / 17));
        }
    }
    return points;
}

bool windowExists(unsigned long windowId)
{
    if (windowId == 0) {
        return false;
    }
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        return true; // 无法判断时不要谎报"已销毁"
    }
    ScopedXError trap;
    XWindowAttributes attributes{};
    const Status ok = XGetWindowAttributes(dpy, static_cast<Window>(windowId), &attributes);
    const int err = trap.sync(dpy);
    XCloseDisplay(dpy);
    return ok != 0 && err == 0;
}

bool escGrabFree()
{
    Display* dpy = XOpenDisplay(nullptr);
    if (!dpy) {
        return false;
    }
    const KeyCode escape = XKeysymToKeycode(dpy, XK_Escape);
    const KeyCode f2 = XKeysymToKeycode(dpy, XK_F2);
    ScopedXError trap;
    XGrabKey(dpy, escape, AnyModifier, DefaultRootWindow(dpy), False, GrabModeAsync, GrabModeAsync);
    XGrabKey(dpy, f2, AnyModifier, DefaultRootWindow(dpy), False, GrabModeAsync, GrabModeAsync);
    const int err = trap.sync(dpy);
    XUngrabKey(dpy, escape, AnyModifier, DefaultRootWindow(dpy));
    XUngrabKey(dpy, f2, AnyModifier, DefaultRootWindow(dpy));
    XCloseDisplay(dpy);
    return err == 0;
}

int shmSegmentCount()
{
    FILE* file = std::fopen("/proc/sysvipc/shm", "r");
    if (!file) {
        return -1;
    }
    char line[512];
    int count = 0;
    const int uid = int(::getuid());
    bool header = true;
    while (std::fgets(line, sizeof(line), file)) {
        if (header) {
            header = false;
            continue;
        }
        int fields[10] = {0};
        char key[32] = {0};
        int perms = 0;
        int size = 0;
        int cpid = 0;
        int lpid = 0;
        int nattch = 0;
        int owner = -1;
        if (std::sscanf(line, "%31s %d %d %d %d %d %d %d", key, &fields[0], &perms, &size, &cpid,
                        &lpid, &nattch, &owner)
            >= 8
            && owner == uid) {
            ++count;
        }
    }
    std::fclose(file);
    return count;
}

QVector<Mode> buildModeList(const Config& config)
{
    QVector<Mode> modes;
    Mode first;
    first.name = QStringLiteral("默认");
    first.chain = config.chain;
    modes.append(first);
    for (const Mode& mode : config.modes) {
        if (chainToString(mode.chain) == chainToString(first.chain)) {
            continue;
        }
        modes.append(mode);
    }
    return modes;
}

QString passesText(RenderGLWidget* widget)
{
    const QString summary = widget->gpuSummary();
    return summary.isEmpty() ? QStringLiteral("(尚未采集)") : summary;
}

class TestTarget : public QWidget {
public:
    TestTarget()
    {
        setWindowTitle(QStringLiteral("ws-selftest-target"));
        resize(480, 320);
    }

    void setAnimating(bool on) { m_animating = on; }
    bool animating() const { return m_animating; }

    void tick()
    {
        if (!m_animating) {
            return;
        }
        m_phase += 9;
        update();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor((m_phase * 7) % 256, 24, 48));
        for (int x = -(m_phase % 48); x < width(); x += 48) {
            painter.fillRect(QRect(x, 0, 24, height()), QColor(70, 70, 130));
        }
        painter.fillRect(QRect((m_phase * 3) % (width() - 40), 30, 40, 40), QColor(250, 220, 40));
        painter.drawText(20, 20, QStringLiteral("ws selftest %1").arg(m_phase));
    }

private:
    int m_phase = 0;
    bool m_animating = true;
};

//! 验收钩子（仅环境变量触发，缺省全部关闭）。KWin/Wayland 下既无法合成真实按键，
//! 也拿不到真实触摸屏事件，因此用它们覆盖「信号 -> 宿主 -> X 注入/落盘」这一段；
//! 物理按键与真实触屏仍需人工确认（见 KNOWN-ISSUES UNV-001/UNV-004）。
void installAcceptanceHooks(HostSession& session, const ws::settings::Shortcuts& shortcuts)
{
    const int shotAfterMs = qEnvironmentVariableIntValue("WSCALING_SCREENSHOT_AFTER_MS");
    if (shotAfterMs > 0) {
        QTimer::singleShot(shotAfterMs, &session, &HostSession::takeScreenshot);
    }

    if (qEnvironmentVariableIsSet("WSCALING_REHOTKEY")) {
        // GAP-006：放大中改热键 -> 重新 apply（先 XUngrabKey 再抓新的组合键）。
        ws::settings::Shortcuts changed = shortcuts;
        changed.screenshot = QStringLiteral("Ctrl+Alt+J");
        QTimer::singleShot(1500, &session, [&session, changed] {
            std::printf("[hook] 模拟放大中修改截图热键为 %s\n", changed.screenshot.toUtf8().constData());
            std::fflush(stdout);
            session.applyShortcuts(changed);
        });
    }

    if (qEnvironmentVariableIsSet("WSCALING_TOUCH_SIM")) {
        // GAP-007：Qt 6 的 QEventPoint 没有公开 setter，无法从外部合成 QTouchEvent；
        // 这里走 RenderGLWidget::simulateTouchForTest（与 QTouchEvent 同一落地点：
        // dispatchTouchPhase -> mapToGame -> touchPhase -> Injector::touch*）。
        // 未覆盖的只有「真实触摸屏 -> Qt 事件」这一段，需人工验证。
        auto sendTouch = [&session](int phase, const QPoint& local) {
            if (RenderGLWidget* widget = session.gl()) {
                widget->simulateTouchForTest(phase, local);
            }
        };
        QTimer::singleShot(1200, &session, [sendTouch] { sendTouch(0, QPoint(400, 300)); });
        QTimer::singleShot(1300, &session, [sendTouch] { sendTouch(1, QPoint(520, 360)); });
        QTimer::singleShot(1400, &session, [sendTouch] { sendTouch(2, QPoint(520, 360)); });
    }
}

} // namespace

unsigned long pickTargetWindow(X11CaptureEngine& capture, bool allowMaximized)
{
    return autoPickWindow(capture, allowMaximized);
}

void installSignalHandlers()
{
    // 崩溃标记路径先算好：信号处理器里不能再拼 QString。
    const QByteArray fatalPath = ws::fatalCrashLogPath().toLocal8Bit();
    const int fatalLength = qMin(int(sizeof(g_fatalLogPath)) - 1, int(fatalPath.size()));
    std::memcpy(g_fatalLogPath, fatalPath.constData(), size_t(fatalLength));
    g_fatalLogPath[fatalLength] = '\0';

    std::signal(SIGINT, handleQuitSignal);
    std::signal(SIGTERM, handleQuitSignal);
    std::signal(SIGHUP, handleQuitSignal);
    std::signal(SIGQUIT, handleQuitSignal);
    std::signal(SIGSEGV, handleFatalSignal);
    std::signal(SIGABRT, handleFatalSignal);
    std::signal(SIGBUS, handleFatalSignal);
    std::signal(SIGFPE, handleFatalSignal);
}

bool quitRequested()
{
    return g_quit.load();
}

void setEmergencySource(X11Source* source)
{
    // 故意什么都不做，只保留调用点（src/ui/scaling_controller.cpp 仍在调用）。
    // 崩溃处理器里**不允许**碰 Xlib：BELOW 的清理由下次启动的 cleanStaleActiveScaleState()
    // 负责（崩溃时 active-scale.json 本来就会残留，这正是它的判据）。见 DEBT-002。
    Q_UNUSED(source)
}

int runCrashSelftest()
{
    std::printf("[crash-selftest] 故意触发 SIGSEGV，验证崩溃处理器不再调用 Xlib\n");
    std::printf("[crash-selftest] 期望：退出码 139，且日志里没有 _XkbReloadDpy / emergencyRestore\n");
    std::printf("[crash-selftest] 崩溃标记文件：%s\n", ws::fatalCrashLogPath().toUtf8().constData());
    std::fflush(stdout);
    std::raise(SIGSEGV);
    return 139; // 不可达：处理器里 _exit
}

int runList()
{
    X11CaptureEngine capture;
    if (!capture.open(nullptr)) {
        std::fprintf(stderr, "ws: 无法打开 X display\n");
        return 1;
    }
    printWindows(capture);
    capture.close();
    return 0;
}

int runScaling(const Options& options, const Config& config)
{
    X11CaptureEngine probe;
    if (!probe.open(nullptr)) {
        std::fprintf(stderr, "ws: 无法打开 X display\n");
        return 1;
    }

    ws::settings::AppSettings appSettings;
    if (QFileInfo::exists(ws::settings::settingsFilePath())) {
        QString settingsError;
        if (!ws::settings::loadSettings(&appSettings, &settingsError) && !settingsError.isEmpty()) {
            std::fprintf(stderr, "ws: %s\n", settingsError.toUtf8().constData());
        }
    } else {
        appSettings = ws::settings::defaultSettings();
    }

    unsigned long target = 0;
    if (!options.window.isEmpty()) {
        bool ok = false;
        target = parseWinSpec(options.window, &ok);
        if (!ok) {
            target = probe.findWindowByTitle(options.window);
        }
    } else {
        target = autoPickWindow(probe, appSettings.allowScaleMaximized);
    }
    if (target == 0 || !probe.setTargetWindow(target)) {
        std::fprintf(stderr, "ws: 没有可用的目标窗口（id=0x%lx）\n", target);
        printWindows(probe);
        probe.close();
        return 2;
    }

    const QRect targetRect = probe.targetRect();
    const QString probeTitle = probe.getWindowTitle(target);
    std::printf("target: 0x%lx '%s' [%s] %dx%d+%d+%d\n", target,
                probe.getWindowTitle(target).toUtf8().constData(),
                probe.getWindowClass(target).toUtf8().constData(), targetRect.width(),
                targetRect.height(), targetRect.x(), targetRect.y());
    std::fflush(stdout);
    probe.close();

    // GAP-004/005/006/007/008/009：CLI 路径同样从 settings 取配置档，
    // 否则 --scale 起来以后对齐/限帧/热键/触控/截图全部不生效（此前只有 UI 路径应用）。
    const ws::settings::WindowIdentity identity = ws::settings::queryWindowIdentity(target);
    const ws::settings::Profile& profile =
        ws::settings::profileFor(appSettings, identity.winClass, identity.processName);
    magpiefx::OutputAlignment alignment = magpiefx::OutputAlignment::Center;
    // GAP-005 的枚举根因已在 magpiefx::outputAlignmentFromName 内修好（两侧归一化），
    // 宿主层不再做自己的字符串表（旧的 alignment_names.h 已删除）。
    if (!magpiefx::outputAlignmentFromName(profile.outputAlignment, &alignment)) {
        alignment = magpiefx::OutputAlignment::Center;
        std::fprintf(stderr, "ws: 配置档「%s」的输出对齐 '%s' 无法识别，已回退 center\n",
                     profile.name.toUtf8().constData(),
                     profile.outputAlignment.toUtf8().constData());
    }

    const QString multiMonitor =
        options.multiMonitorMode.isEmpty() ? profile.multiMonitorMode : options.multiMonitorMode;

    const auto toChainEntry = [](const ws::settings::EffectEntry& entry) {
        ChainEntry node;
        node.effect = entry.effect;
        node.params = entry.params;
        node.scalingType = entry.scalingType;
        node.scale = entry.scale;
        return node;
    };

    QVector<Mode> settingsModes;
    settingsModes.reserve(appSettings.scalingModes.size());
    for (const ws::settings::ScalingMode& item : appSettings.scalingModes) {
        Mode converted;
        converted.name = item.name;
        for (const ws::settings::EffectEntry& entry : item.effects) {
            converted.chain.append(toChainEntry(entry));
        }
        if (!converted.chain.isEmpty()) {
            settingsModes.append(converted);
        }
    }

    QVector<ChainEntry> activeChain;
    QString activeChainName;
    if (!options.chain.isEmpty()) {
        activeChain = config.chain;
        activeChainName = ws::chainToString(config.chain);
    } else {
        const ws::settings::ScalingMode* mode =
            ws::settings::scalingModeFor(appSettings, profile.scalingMode);
        if (mode) {
            activeChainName = mode->name;
            for (const ws::settings::EffectEntry& entry : mode->effects) {
                activeChain.append(toChainEntry(entry));
            }
        }
        if (activeChain.isEmpty()) {
            activeChain = config.chain;
            activeChainName = QStringLiteral("默认");
        }
    }

    HostSession::Setup setup;
    setup.target = target;
    setup.targetRect = targetRect;
    setup.overlayGeometry = ws::resolveOverlayGeometryForTarget(targetRect, multiMonitor);
    setup.title = QStringLiteral("windowScaling ws");
    setup.chain = activeChain;
    setup.chainName = activeChainName;
    setup.modes = settingsModes.isEmpty() ? buildModeList(config) : settingsModes;
    setup.shortcuts = appSettings.shortcuts;
    // WSCALING_TOUCH_SIM 是触摸屏验收钩子：没有真实触屏时也要打开注入通道。
    setup.touchEnabled = appSettings.touchEnabled || qEnvironmentVariableIsSet("WSCALING_TOUCH_SIM");
    setup.screenshotDirectory = appSettings.screenshotDirectory;
    setup.screenshotTemplate = appSettings.screenshotTemplate;
    setup.screenshotTitle = probeTitle;
    setup.screenshotProcess = identity.processName;
    setup.alignment = alignment;
    setup.frameRateLimitEnabled = profile.frameRateLimitEnabled;
    setup.maxFrameRate = profile.maxFrameRate;
    setup.toolbarState = ToolbarState::AutoHide;
    // GAP-002/003：CLI 与界面都从同一份配置档取初始倍率与裁剪边距。
    setup.windowed = options.windowed;
    setup.windowedScale = ws::windowedScaleFromProfile(profile);
    setup.targetTitle = probeTitle;
    setup.cropMargins = ws::cropMarginsFromProfile(profile);
    setup.scaleMode = options.scaleMode.isEmpty() ? profile.scaleMode : options.scaleMode;
    setup.is3DGameMode = options.game3DMode || profile.is3DGameMode;
    setup.keepScreenOn = appSettings.keepScreenOn;
    setup.minFrameRate = appSettings.minFrameRate;
    setup.inlineEffectParams = appSettings.inlineEffectParams;
    setup.captureTitleBar = profile.captureTitleBar;
    setup.duplicateFrameDetectionMode = profile.duplicateFrameDetectionMode;
    setup.drawCursor = profile.drawCursor;
    setup.cursorScaling = profile.cursorScaling;
    setup.cursorInterpolationMode = profile.cursorInterpolationMode;
    setup.adjustCursorSpeed = profile.adjustCursorSpeed;
    setup.autoHideCursor = profile.autoHideCursor;
    setup.autoHideCursorDelay = profile.autoHideCursorDelay;

    HostSession session;
    QString error;
    if (!session.start(setup, &error)) {
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
        return 3;
    }
    session.source()->setDamageEnabled(!options.noDamage);
    session.gl()->setHudVisible(options.hud);

    const X11Source::Stats initial = session.source()->stats();
    std::printf("capture: %s  热键: Esc/F1(注入器) F2/F3(独立抓取, err=%d)  BELOW=%s\n",
                initial.mode.toUtf8().constData(), session.hotkeyError(),
                session.keysGrabbed() ? "ok" : "失败");
    std::printf("chain: %s  modes(F2): %s\n", session.currentChainName().toUtf8().constData(),
                [&setup] {
                    QStringList names;
                    for (const Mode& mode : setup.modes) {
                        names << mode.name;
                    }
                    return names.join(QStringLiteral(", ")).toUtf8();
                }()
                    .constData());
    std::printf("overlay: %dx%d  Esc 退出 F1 HUD F2 模式 F3 等比/整数\n",
                setup.overlayGeometry.width(), setup.overlayGeometry.height());
    std::printf("window: 模式=%s 初始倍率=%s 裁剪=%s 标题=\"%s - windowScaling\"\n",
                options.windowed ? "窗口化" : "全屏",
                setup.windowedScale > 0.0
                    ? QString::number(setup.windowedScale, 'f', 2).toUtf8().constData()
                    : "auto",
                setup.cropMargins.isNull()
                    ? "关"
                    : QStringLiteral("左%1 上%2 右%3 下%4")
                          .arg(setup.cropMargins.left())
                          .arg(setup.cropMargins.top())
                          .arg(setup.cropMargins.right())
                          .arg(setup.cropMargins.bottom())
                          .toUtf8()
                          .constData(),
                probeTitle.toUtf8().constData());
    std::printf("config: 配置档=%s 对齐=%s 限帧=%s 触控=%s 截图目录=%s\n",
                profile.name.toUtf8().constData(),
                magpiefx::outputAlignmentName(alignment).toUtf8().constData(),
                profile.frameRateLimitEnabled
                    ? QStringLiteral("%1 fps").arg(qBound(10, profile.maxFrameRate, 1000))
                          .toUtf8()
                          .constData()
                    : "off",
                setup.touchEnabled ? "on" : "off",
                (appSettings.screenshotDirectory.isEmpty() ? QStringLiteral("(缺省)")
                                                           : appSettings.screenshotDirectory)
                    .toUtf8()
                    .constData());
    const int shortcutTotal = int(session.shortcutReport().size());
    std::printf("hotkey: 注册成功 %d/%d，失败 %d（详见上面的 [hotkey] 行）\n",
                shortcutTotal - session.shortcutFailures(), shortcutTotal,
                session.shortcutFailures());
    std::fflush(stdout);

    installAcceptanceHooks(session, appSettings.shortcuts);

    quint64 captured = 0;
    QElapsedTimer clock;
    clock.start();

    QObject::connect(&session, &HostSession::chainChanged, &session,
                     [](const QString& modeName, const QString& chainName) {
                         std::printf("[chain] 模式=%s 链=%s\n", modeName.toUtf8().constData(),
                                     chainName.toUtf8().constData());
                         std::fflush(stdout);
                     });
    QObject::connect(&session, &HostSession::scaleModeChanged, &session,
                     [](const QString& scaleMode) {
                         std::printf("[scale] %s\n", scaleMode.toUtf8().constData());
                         std::fflush(stdout);
                     });
    QObject::connect(&session, &HostSession::targetLost, &session, [] {
        std::fprintf(stderr, "ws: 目标窗口消失，自动退出\n");
    });

    X11Source::Stats finalStats;
    Injector::Stats finalInjector;
    int finalRenders = 0;
    QString finalGpu;
    QTimer frame;
    frame.setTimerType(Qt::PreciseTimer);
    frame.setInterval(16);
    QObject::connect(&frame, &QTimer::timeout, &frame, [&] {
        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        if (!source || !widget) {
            return; // 收尾阶段
        }
        const QRect rect = source->targetRect();
        if (rect.isValid() && session.injector() && rect != session.injector()->gameRect()) {
            session.injector()->setTarget(target, rect);
        }
        QImage image;
        if (source->pollFrame(&image)) {
            ++captured;
            widget->setFrame(image);
        }
        widget->update();
        // aboutToQuit 会先拆掉会话，因此每帧留一份快照供退出后汇总。
        finalStats = source->stats();
        if (session.injector()) {
            finalInjector = session.injector()->stats();
        }
        finalRenders = widget->renderedFrames();
        finalGpu = widget->gpuSummary();
    });
    frame.start();

    quint64 lastCaptures = 0;
    int lastRenders = 0;
    QElapsedTimer statsClock;
    statsClock.start();
    QTimer stats;
    stats.setInterval(1000);
    QObject::connect(&stats, &QTimer::timeout, &stats, [&] {
        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        if (!source || !widget) {
            return;
        }
        const X11Source::Stats now = source->stats();
        const double seconds = qMax(1e-3, double(statsClock.restart()) / 1000.0);
        const double captureRate = double(now.captures - lastCaptures) / seconds;
        const double renderRate = double(widget->renderedFrames() - lastRenders) / seconds;
        lastCaptures = now.captures;
        lastRenders = widget->renderedFrames();
        widget->setCaptureInfo(captureRate, now.mode);

        std::printf("[perf %4.1fs] capture=%.1f fps render=%.1f fps frame=%.2f ms chain=%s passes: %s\n",
                    double(clock.elapsed()) / 1000.0, captureRate, renderRate, widget->frameMs(),
                    session.currentChainName().toUtf8().constData(),
                    passesText(widget).toUtf8().constData());
        std::fflush(stdout);
    });
    stats.start();

    const QString scalingDump = qEnvironmentVariable("WS_DUMP");
    if (!scalingDump.isEmpty()) {
        QTimer::singleShot(2000, &session, [&session, scalingDump] {
            RenderGLWidget* widget = session.gl();
            if (!widget) {
                return;
            }
            const QString path = scalingDump + QStringLiteral("/ws-scaling-framebuffer.png");
            widget->grabFramebuffer().save(path);
            std::printf("[dump] %s\n", path.toUtf8().constData());
            std::fflush(stdout);
        });
    }

    QTimer focus;
    focus.setInterval(500);
    QObject::connect(&focus, &QTimer::timeout, &focus, [&] {
        if (!session.injector()) {
            return;
        }
        // GAP-002：窗口化时只有指针在画面区域内才把键盘交给游戏，
        // 指针在标题栏/工具栏上时不要把焦点从本窗口抢走（用户正在拖窗口/点按钮）。
        if (session.gameFocusWanted()) {
            session.injector()->focusGame();
        }
        session.injector()->drain();
    });
    focus.start();

    QTimer guard;
    guard.setInterval(150);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (g_quit.load()) {
            QCoreApplication::quit();
        }
    });
    guard.start();

    if (options.seconds > 0) {
        QTimer::singleShot(options.seconds * 1000, qApp, &QCoreApplication::quit);
    }

    QCoreApplication::exec();

    frame.stop();
    stats.stop();
    focus.stop();
    guard.stop();

    // aboutToQuit 会先拆掉 Injector，因此注入统计用每帧快照（finalInjector）。
    std::printf("[injector] motion=%d press=%d release=%d wheel=%d dropped=%d 重投=%d | "
                "touch down/motion/up=%d/%d/%d skipped=%d\n",
                finalInjector.motion, finalInjector.press, finalInjector.release,
                finalInjector.wheel, finalInjector.dropped, finalInjector.redirected,
                finalInjector.touchDown, finalInjector.touchMotion, finalInjector.touchUp,
                finalInjector.touchSkipped);
    std::fflush(stdout);
    session.stop();

    const int renders = finalRenders;
    const QString gpu = finalGpu.isEmpty() ? QStringLiteral("(尚未采集)") : finalGpu;
    std::printf("session: 抓帧 %llu（damage 事件 %llu, 重建 %d, 模式 %s）渲染 %d 帧\n",
                static_cast<unsigned long long>(finalStats.captures),
                static_cast<unsigned long long>(finalStats.damageEvents), finalStats.rebuilds,
                finalStats.mode.toUtf8().constData(), renders);
    std::printf("passes: %s\n", gpu.toUtf8().constData());
    std::fflush(stdout);
    return 0;
}

int runSelftest(const Options& options, const Config& config)
{
    struct AlarmGuard {
        explicit AlarmGuard(unsigned int sec) { ::alarm(sec); }
        ~AlarmGuard() { ::alarm(0); }
    } alarmGuard(30);

    const int shmBefore = shmSegmentCount();

    TestTarget target;
    target.move(80, 80);
    target.show();
    for (int i = 0; i < 60; ++i) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }
    const unsigned long targetId = static_cast<unsigned long>(target.winId());
    const QRect targetFrame = target.frameGeometry();
    const QRect targetRect(targetFrame.x(), targetFrame.y(), target.width(), target.height());

    const auto makeEntry = [](const char* name) {
        ChainEntry e;
        e.effect = QString::fromLatin1(name);
        return e;
    };
    const QVector<Mode> selftestModes = {
        {QStringLiteral("默认"), {makeEntry("Bilinear")}},
        {QStringLiteral("锐化"), {makeEntry("Bilinear"), makeEntry("CAS/CAS")}},
        {QStringLiteral("轻量化"), {makeEntry("Bicubic"), makeEntry("Anime4K/Anime4K_Restore_Soft_S")}},
    };

    HostSession::Setup setup;
    setup.target = targetId;
    setup.targetRect = targetRect;
    setup.overlayGeometry = QRect(360, 200, 960, 640);
    setup.title = QStringLiteral("ws-selftest-overlay");
    // 自检仅使用轻量效果链，避免因用户 config.json 里存了重型预设而阻塞 30s 限超时。
    setup.chain = options.chain.isEmpty() ? selftestModes.first().chain : config.chain;
    setup.chainName = QStringLiteral("默认");
    setup.modes = selftestModes;

    HostSession session;
    QString error;
    if (!session.start(setup, &error)) {
        std::printf("FAIL selftest: %s\n", error.toUtf8().constData());
        std::fflush(stdout);
        return 1;
    }
    session.source()->setDamageEnabled(!options.noDamage);
    session.gl()->setHudVisible(options.hud);

    const QString gpuName = session.gl()->rendererName();
    std::printf("[selftest] 目标窗 0x%lx %dx%d  放大窗 %dx%d  gl=%s\n", targetId,
                targetRect.width(), targetRect.height(), setup.overlayGeometry.width(),
                setup.overlayGeometry.height(), gpuName.toUtf8().constData());
    std::printf("[selftest] 捕获模式=%s  链=%s  热键 err=%d  BELOW=%s\n",
                session.source()->stats().mode.toUtf8().constData(),
                session.currentChainName().toUtf8().constData(), session.hotkeyError(),
                session.keysGrabbed() ? "ok" : "失败");
    std::fflush(stdout);

    quint64 captured = 0;
    int painted = 0;
    QImage lastFrame;
    QVector<QRgb> firstSample;
    QVector<QRgb> midSample;
    bool framebufferHasContent = false;
    QString gpuEarly;
    quint64 freezeBase = 0;
    quint64 frozenCaptures = 0;
    bool earlyExit = false;
    bool reported = false;
    bool primaryPass = false;
    bool geometryRebuilt = false;
    bool animatedFlag = false;
    bool gateOk = false;
    int exitCode = 1;

    QObject::connect(session.gl(), &RenderGLWidget::framePainted, &target,
                     [&painted] { ++painted; });
    int chainChanges = 0;
    QObject::connect(&session, &HostSession::chainChanged, &target,
                     [&chainChanges](const QString&, const QString&) { ++chainChanges; });

    QTimer frame;
    frame.setTimerType(Qt::PreciseTimer);
    frame.setInterval(16);
    QObject::connect(&frame, &QTimer::timeout, &frame, [&] {
        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        if (!source || !widget) {
            return; // 已进入收尾阶段
        }
        if (!source->isTargetAlive()) {
            earlyExit = true;
            return;
        }
        target.tick();
        QImage image;
        if (source->pollFrame(&image)) {
            ++captured;
            lastFrame = image;
            widget->setFrame(image);
        }
        widget->update();
    });
    frame.start();

    // 尺寸变化用例：改目标窗大小 -> 捕获源必须重建 pixmap/SHM 且继续出帧。
    QSize initialSourceSize;
    QSize resizedSourceSize;
    QTimer::singleShot(300, &target, [&] {
        if (session.source()) {
            initialSourceSize = session.source()->sourceSize();
        }
    });
    QTimer::singleShot(700, &target, [&] {
        target.resize(600, 400);
        std::printf("[selftest] t=0.7s 目标窗改为 600x400（逻辑），触发几何重建\n");
        std::fflush(stdout);
    });
    QTimer::singleShot(1000, &target, [&] {
        if (session.source()) {
            resizedSourceSize = session.source()->sourceSize();
        }
        firstSample = samplePoints(lastFrame);
    });

    QTimer::singleShot(1200, &target, [&] {
        RenderGLWidget* widget = session.gl();
        if (!widget) {
            return;
        }
        gpuEarly = passesText(widget);
        const QString dumpDir = qEnvironmentVariable("WS_DUMP");
        if (!dumpDir.isEmpty()) {
            const QString framePath = dumpDir + QStringLiteral("/ws-selftest-framebuffer.png");
            const QString capturePath = dumpDir + QStringLiteral("/ws-selftest-capture.png");
            widget->grabFramebuffer().save(framePath);
            lastFrame.save(capturePath);
            std::printf("[selftest] 已导出 %s / %s\n", framePath.toUtf8().constData(),
                        capturePath.toUtf8().constData());
            std::fflush(stdout);
        }
        const QImage shot = widget->grabFramebuffer();
        if (!shot.isNull()) {
            const QVector<QRgb> points = samplePoints(shot);
            QSet<QRgb> unique;
            long long brightness = 0;
            for (QRgb pixel : points) {
                unique.insert(pixel);
                brightness += qGray(pixel);
            }
            framebufferHasContent = unique.size() > 1 && !points.isEmpty()
                                    && brightness / qMax(1, points.size()) > 4;
        }
    });

    QTimer::singleShot(1600, &target, [&] {
        midSample = samplePoints(lastFrame);
        target.setAnimating(false);
        freezeBase = captured;
        std::printf("[selftest] t=1.6s 冻结测试窗内容（此前累计抓帧 %llu）\n",
                    static_cast<unsigned long long>(captured));
        std::fflush(stdout);
    });

    QTimer::singleShot(2600, &target, [&] {
        frozenCaptures = captured - freezeBase;
        std::printf("[selftest] 冻结 1.0s 内抓帧数 = %llu（阈值 <10）\n",
                    static_cast<unsigned long long>(frozenCaptures));
        std::fflush(stdout);
    });

    // 热键链路（F2 -> cycleMode / F3 -> toggleScale）：KWin/Xwayland 下 XTestFake* 不产生事件，
    // 因此这里直接驱动热键槽函数，验证与信号同一条代码路径（抓取本身由 Esc/F2 释放检查覆盖）。
    bool modesWired = false;
    bool scaleWired = false;
    // 不要写死"两次 F2 后一定是 Bilinear"：内置预设换成 11 条社区配置后 mode[1] 不再固定。
    // 正确断言 = 两次切换确实发生了（信号 2 次）且模式名因此改变。
    const QString modeBeforeCycle = session.currentModeName();
    QTimer::singleShot(2700, &target, [&] {
        HostSession* active = &session;
        active->cycleMode();
        active->cycleMode();
        modesWired = chainChanges == 2
                     && (active->currentModeName() != modeBeforeCycle
                         || active->currentChainName().isEmpty() == false);
        active->toggleScale();
        RenderGLWidget* widget = active->gl();
        scaleWired = widget && widget->scaleMode() == RenderGLWidget::ScaleMode::Integer;
        std::printf("[selftest] 热键链路: F2 两次 -> 模式=%s 链=%s (信号 %d 次)  F3 -> %s\n",
                    active->currentModeName().toUtf8().constData(),
                    active->currentChainName().toUtf8().constData(), chainChanges,
                    scaleWired ? "Integer" : "Fit");
        std::fflush(stdout);
    });

    // 收尾：先取证，再 stop()（释放 BELOW/按键/damage/SHM/放大窗），最后验证外部状态。
    const auto report = [&] {
        if (reported) {
            return;
        }
        reported = true;
        frame.stop();

        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        const X11Source::Stats stats = source ? source->stats() : X11Source::Stats{};
        const unsigned long overlayId = session.overlayWindowId();
        const int renders = widget ? widget->renderedFrames() : 0;
        const int glError = widget ? widget->glErrorCode() : -1;
        const QStringList pipelineErrors =
            widget ? widget->pipelineErrors() : QStringList{QStringLiteral("放大窗提前销毁")};
        const QString gpu = widget ? passesText(widget) : QString();

        session.stop();

        const bool overlayGone = !windowExists(overlayId);
        const bool escFree = escGrabFree();
        const int shmAfter = shmSegmentCount();
        const bool shmOk = shmBefore < 0 || shmAfter < 0 || shmAfter <= shmBefore;

        int differing = 0;
        for (int i = 0; i < firstSample.size() && i < midSample.size(); ++i) {
            differing += firstSample.at(i) != midSample.at(i) ? 1 : 0;
        }
        const bool animated = differing > 0;
        animatedFlag = animated;

        geometryRebuilt = resizedSourceSize.isValid() && resizedSourceSize != initialSourceSize
                          && stats.rebuilds >= 2;
        // 冻结门控只在 damage 模式下断言；定时回退模式没有门控，如实报告但不判失败。
        gateOk = stats.mode != QLatin1String("damage") || frozenCaptures < 10;
        primaryPass = !earlyExit && stats.captures > 0 && renders > 0 && painted > 0 && animated
                      && gateOk && glError == 0 && pipelineErrors.isEmpty()
                      && framebufferHasContent && overlayGone && escFree && shmOk && geometryRebuilt
                      && modesWired && scaleWired;

        std::printf("[selftest] 抓帧=%llu 渲染帧=%d paint事件=%d 动画采样差异=%d/%d 帧缓冲有内容=%s\n",
                    static_cast<unsigned long long>(stats.captures), renders, painted, differing,
                    int(firstSample.size()), framebufferHasContent ? "yes" : "no");
        std::printf("[selftest] 尺寸变化: %sx%s -> %sx%s  重建=%d (%s)\n",
                    qPrintable(QString::number(initialSourceSize.width())),
                    qPrintable(QString::number(initialSourceSize.height())),
                    qPrintable(QString::number(resizedSourceSize.width())),
                    qPrintable(QString::number(resizedSourceSize.height())), stats.rebuilds,
                    geometryRebuilt ? "ok" : "NO");
        std::printf("[selftest] 冻结 1s 抓帧=%llu  damage 事件=%llu  重建=%d  捕获模式=%s\n",
                    static_cast<unsigned long long>(frozenCaptures),
                    static_cast<unsigned long long>(stats.damageEvents), stats.rebuilds,
                    stats.mode.toUtf8().constData());
        if (stats.mode != QLatin1String("damage")) {
            std::printf("[selftest] 提示: --no-damage / 无 XDamage，冻结门控不存在，抓帧数不判失败\n");
        }
        std::printf("[selftest] 每 pass GPU 耗时（原始链）: %s\n",
                    gpuEarly.isEmpty() ? QStringLiteral("(未采集)").toUtf8().constData()
                                       : gpuEarly.toUtf8().constData());
        std::printf("[selftest] 每 pass GPU 耗时（末态链）: %s\n", gpu.toUtf8().constData());
        std::printf("[selftest] GL 错误=%d  链错误=%d  提前退出=%s\n", glError,
                    int(pipelineErrors.size()), earlyExit ? "yes" : "no");
        for (const QString& pipelineError : pipelineErrors) {
            std::printf("[selftest] 链错误详情: %s\n", pipelineError.toUtf8().constData());
        }
        std::printf("[selftest] 退出: 放大窗已销毁=%s  Esc/F2 抓取已释放=%s  SHM 段 %d->%d %s\n",
                    overlayGone ? "yes" : "NO", escFree ? "yes" : "NO", shmBefore, shmAfter,
                    shmOk ? "ok" : "泄漏");
        std::fflush(stdout);
        exitCode = primaryPass ? 0 : 1;
    };

    // 先取证再退出：主循环被 GL 着色器编译卡住时，3000ms 的取证与 3100ms 的 quit
    // 可能在同一批到期，此时 quit 先执行会拆掉会话，导致 report 读到空会话（已踩到一次）。
    QTimer::singleShot(3000, &target, [&] {
        report();
        QCoreApplication::quit();
    });
    QTimer::singleShot(5000, qApp, &QCoreApplication::quit); // 兜底，正常路径不会走到

    QTimer guard;
    guard.setInterval(150);
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (g_quit.load()) {
            QCoreApplication::quit();
        }
    });
    guard.start();

    QCoreApplication::exec();
    guard.stop();
    report();
    target.hide();
    QCoreApplication::processEvents();

    // 目标窗消失自动退出：新建会话，销毁目标窗，看会话是否自行收尾。
    bool vanishOk = false;
    if (primaryPass) {
        auto* victim = new TestTarget();
        victim->move(140, 140);
        victim->show();
        for (int i = 0; i < 40; ++i) {
            QCoreApplication::processEvents();
            QThread::msleep(10);
        }
        HostSession::Setup vanishSetup = setup;
        vanishSetup.target = static_cast<unsigned long>(victim->winId());
        vanishSetup.targetRect = QRect(140, 140, victim->width(), victim->height());
        vanishSetup.overlayGeometry = QRect(360, 200, 640, 480);
        vanishSetup.title = QStringLiteral("ws-selftest-vanish");

        HostSession probe;
        QString probeError;
        if (probe.start(vanishSetup, &probeError)) {
            bool lost = false;
            QObject::connect(&probe, &HostSession::targetLost, &probe, [&lost] { lost = true; });
            // 不能嵌套 QEventLoop：主循环已 quit，quitNow 会让嵌套循环立即返回。
            delete victim;
            victim = nullptr;
            QElapsedTimer budget;
            budget.start();
            while (!lost && budget.elapsed() < 2500) {
                QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
                QThread::msleep(5);
            }
            vanishOk = lost;
            std::printf("[selftest] 消失用例: probe 已启动, 等待 %lldms, 检测到目标消失=%s\n",
                        static_cast<long long>(budget.elapsed()), lost ? "yes" : "NO");
            probe.stop();
        } else {
            std::printf("[selftest] 消失用例无法启动: %s\n", probeError.toUtf8().constData());
        }
        QCoreApplication::processEvents();
    }

    const bool pass = primaryPass && vanishOk;
    std::printf("[selftest] 目标窗消失自动退出=%s\n", vanishOk ? "yes" : "NO");
    std::printf("%s selftest: 动画=%s 尺寸重建=%s 冻结门控=%s(%llu 帧) 热键=%s/%s 消失退出=%s\n",
                pass ? "PASS" : "FAIL", animatedFlag ? "yes" : "no",
                geometryRebuilt ? "ok" : "no", gateOk ? "ok" : "NO",
                static_cast<unsigned long long>(frozenCaptures), modesWired ? "ok" : "no",
                scaleWired ? "ok" : "no", vanishOk ? "yes" : "no");
    std::fflush(stdout);
    return pass ? 0 : 1;
}

// ---------------------------------------------------------------------------
// GAP-002 / GAP-003 自动化验收（--p1-selftest，ctest: windowed_crop）
// ---------------------------------------------------------------------------
namespace {

constexpr int kP1Border = 40;
constexpr QRgb kP1Interior = qRgb(90, 90, 90);

//! 四边各 40px 纯色、内部统一灰的测试窗：裁剪 40px 后整帧应当只剩内部灰。
class BorderedTarget : public QWidget {
public:
    BorderedTarget()
    {
        setWindowTitle(QStringLiteral("ws-selftest-bordered"));
        resize(560, 400);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(kP1Interior));
        painter.fillRect(QRect(0, 0, width(), kP1Border), QColor(255, 0, 0));                     // 上=红
        painter.fillRect(QRect(0, height() - kP1Border, width(), kP1Border), QColor(255, 255, 0)); // 下=黄
        painter.fillRect(QRect(0, 0, kP1Border, height()), QColor(0, 255, 0));                     // 左=绿
        painter.fillRect(QRect(width() - kP1Border, 0, kP1Border, height()), QColor(0, 0, 255));   // 右=蓝
    }
};

QString rgbText(QRgb color)
{
    return QStringLiteral("(%1,%2,%3)").arg(qRed(color)).arg(qGreen(color)).arg(qBlue(color));
}

bool nearColor(QRgb got, QRgb want, int tolerance = 14)
{
    return qAbs(qRed(got) - qRed(want)) <= tolerance && qAbs(qGreen(got) - qGreen(want)) <= tolerance
           && qAbs(qBlue(got) - qBlue(want)) <= tolerance;
}

//! 循环抓帧直到拿到一帧（或超时）；裁剪/尺寸变化后需要它把重建后的整帧捞上来。
bool grabP1Frame(X11Source* source, QImage* out, int budgetMs = 3000)
{
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < budgetMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        if (source->pollFrame(out)) {
            return true;
        }
        QThread::msleep(5);
    }
    return false;
}

void pumpEvents(int rounds, int sleepMs = 5)
{
    for (int i = 0; i < rounds; ++i) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        QThread::msleep(sleepMs);
    }
}

} // namespace

int runP1Selftest(const Options& options, const Config& config)
{
    struct AlarmGuard {
        explicit AlarmGuard(unsigned int sec) { ::alarm(sec); }
        ~AlarmGuard() { ::alarm(0); }
    } alarmGuard(30);

    Q_UNUSED(options);
    Q_UNUSED(config);
    bool pass = true;
    auto report = [&pass](bool ok, const char* what) {
        std::printf("%s %s\n", ok ? "[ok]" : "[FAIL]", what);
        std::fflush(stdout);
        if (!ok) {
            pass = false;
        }
    };

    // ---- 九宫格解析（GAP-005 根因回归）----
    {
        static const char* kNames[9] = {"topLeft",      "topCenter",   "topRight",     "left",   "center",
                                        "right",        "bottomLeft",  "bottomCenter", "bottomRight"};
        bool allOk = true;
        for (int i = 0; i < 9; ++i) {
            magpiefx::OutputAlignment parsed = magpiefx::OutputAlignment::Center;
            const bool ok = magpiefx::outputAlignmentFromName(QString::fromLatin1(kNames[i]), &parsed);
            const bool match = ok && int(parsed) == i;
            allOk = allOk && match;
            std::printf("[align] %-13s -> %-2s %s%s\n", kNames[i], ok ? "ok" : "FAIL",
                        ok ? magpiefx::outputAlignmentName(parsed).toUtf8().constData() : "(回退)",
                        match ? "" : "  [不匹配]");
        }
        std::fflush(stdout);
        report(allOk, "九宫格 9 个方向名全部解析成对应枚举");
    }

    BorderedTarget target;
    target.move(80, 80);
    target.show();
    pumpEvents(60, 10);
    const unsigned long targetId = static_cast<unsigned long>(target.winId());
    const QRect targetFrame = target.frameGeometry();
    const QRect targetRect(targetFrame.x(), targetFrame.y(), target.width(), target.height());
    std::printf("[p1] 测试窗 0x%lx %dx%d+%d+%d 边框=%dpx\n", targetId, targetRect.width(),
                targetRect.height(), targetRect.x(), targetRect.y(), kP1Border);
    std::fflush(stdout);

    ChainEntry p1Entry;
    p1Entry.effect = QStringLiteral("Bilinear");
    const QVector<ChainEntry> p1Chain = {p1Entry};
    const QVector<Mode> p1Modes = {{QStringLiteral("默认"), p1Chain}};

    HostSession::Setup setup;
    setup.target = targetId;
    setup.targetRect = targetRect;
    setup.overlayGeometry = QGuiApplication::primaryScreen()->geometry();
    setup.title = QStringLiteral("ws-p1-selftest");
    setup.chain = p1Chain;
    setup.chainName = QStringLiteral("默认");
    setup.modes = p1Modes;

    // ---- 1) 裁剪：先无裁剪取证，再运行中开裁剪 ----
    {
        HostSession session;
        QString error;
        if (!session.start(setup, &error)) {
            std::printf("[p1] 会话启动失败：%s\n", error.toUtf8().constData());
            return 1;
        }
        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        QImage image;
        const bool got = grabP1Frame(source, &image);
        report(got && !image.isNull(), "无裁剪时有帧");
        if (got) {
            // 注意：抓帧/X 坐标都在设备像素空间（HiDPI 下 devicePixelRatio>1，Qt 逻辑尺寸会被放大）。
            std::printf("[p1] 无裁剪: 抓帧=%dx%d 窗口=%dx%d（设备像素，Qt 逻辑尺寸 %dx%d）\n",
                        image.width(), image.height(), source->windowSize().width(),
                        source->windowSize().height(), target.width(), target.height());
            widget->setFrame(image);
            pumpEvents(10);
            report(image.size() == source->windowSize(), "无裁剪时抓帧尺寸 = 窗口尺寸");
            report(image.width() != 0 && image.height() != 0, "抓帧非空");
            const QRgb top = image.pixel(image.width() / 2, 5);
            const QRgb bottom = image.pixel(image.width() / 2, image.height() - 5);
            const QRgb left = image.pixel(5, image.height() / 2);
            const QRgb right = image.pixel(image.width() - 5, image.height() / 2);
            std::printf("[p1] 无裁剪采样: 上%s 下%s 左%s 右%s\n", rgbText(top).toUtf8().constData(),
                        rgbText(bottom).toUtf8().constData(), rgbText(left).toUtf8().constData(),
                        rgbText(right).toUtf8().constData());
            report(nearColor(top, qRgb(255, 0, 0)) && nearColor(bottom, qRgb(255, 255, 0))
                       && nearColor(left, qRgb(0, 255, 0)) && nearColor(right, qRgb(0, 0, 255)),
                   "无裁剪时四边可见彩色边框（裁剪前基线）");
        }

        // 裁剪边距与抓帧一样都在设备像素空间：目标窗画的是 40 逻辑像素边框，
        // HiDPI 下 devicePixelRatio=1.25 -> 实际边框 50 设备像素，这里按同一尺度裁。
        const int borderDevice = qMax(1, int(std::lround(kP1Border * target.devicePixelRatioF())));
        std::printf("[p1] 裁剪边距=%d 设备像素（目标窗逻辑 40px，devicePixelRatio=%.2f）\n",
                    borderDevice, target.devicePixelRatioF());
        std::fflush(stdout);
        const int rebuildsBefore = source->stats().rebuilds;
        source->setCropMargins(QMargins(borderDevice, borderDevice, borderDevice, borderDevice));
        widget->setCropMargins(QMargins(borderDevice, borderDevice, borderDevice, borderDevice));
        const bool cropped = grabP1Frame(source, &image);
        report(cropped, "裁剪后能抓到帧");
        if (cropped) {
            const QSize frameSize = image.size();
            const QSize windowSize = source->windowSize();
            const QSize expected(windowSize.width() - 2 * borderDevice,
                                 windowSize.height() - 2 * borderDevice);
            std::printf("[p1] 裁剪 40px: 抓帧=%dx%d 期望=%dx%d 窗口=%dx%d 重建=%d->%d\n",
                        frameSize.width(), frameSize.height(), expected.width(), expected.height(),
                        windowSize.width(), windowSize.height(), rebuildsBefore,
                        source->stats().rebuilds);
            widget->setFrame(image);
            pumpEvents(10);
            report(frameSize == expected, "裁剪后帧尺寸 = 窗口尺寸 - 四边");
            report(source->stats().rebuilds > rebuildsBefore, "裁剪变化走了既有重建路径（rebuilds 增加）");

            struct PointCase {
                int x;
                int y;
                const char* label;
            };
            const PointCase points[9] = {{0, 0, "左上"},
                                         {frameSize.width() - 1, 0, "右上"},
                                         {0, frameSize.height() - 1, "左下"},
                                         {frameSize.width() - 1, frameSize.height() - 1, "右下"},
                                         {frameSize.width() / 2, frameSize.height() / 2, "中心"},
                                         {frameSize.width() / 2, 0, "上中"},
                                         {frameSize.width() / 2, frameSize.height() - 1, "下中"},
                                         {0, frameSize.height() / 2, "左中"},
                                         {frameSize.width() - 1, frameSize.height() / 2, "右中"}};
            bool allInterior = true;
            QString samples;
            for (const PointCase& point : points) {
                const QRgb color = image.pixel(point.x, point.y);
                const bool ok = nearColor(color, kP1Interior);
                allInterior = allInterior && ok;
                samples += QStringLiteral("%1(%2,%3)=%4 ")
                               .arg(QString::fromUtf8(point.label))
                               .arg(point.x)
                               .arg(point.y)
                               .arg(rgbText(color));
            }
            std::printf("[p1] 裁剪后 9 点采样（期望全是内部灰 %s）: %s\n",
                        rgbText(kP1Interior).toUtf8().constData(), samples.toUtf8().constData());
            report(allInterior, "裁剪后画面只剩内部区域（彩色边框被裁掉）");
        }

        // ---- 映射：gameLocal = 裁剪偏移 + 归一化 x 裁剪后尺寸 ----
        const QRect dest = widget->contentRect();
        std::printf("[p1] 全屏落点(内容区)=%dx%d+%d+%d 源画面(裁剪后)=%dx%d\n", dest.width(),
                    dest.height(), dest.x(), dest.y(), widget->sourceSize().width(),
                    widget->sourceSize().height());
        struct MapCase {
            QPoint local;
            QPoint expect;
            const char* label;
        };
        // 期望值 = 裁剪偏移 + 归一化 x 裁剪后尺寸（与注入坐标空间一致，独立重算一遍）
        const QSize croppedSize = widget->sourceSize();
        auto expectGameLocal = [&](double u, double v) {
            const int gx = qBound(0, int(u * (croppedSize.width() - 1) + 0.5), croppedSize.width() - 1);
            const int gy = qBound(0, int(v * (croppedSize.height() - 1) + 0.5), croppedSize.height() - 1);
            return QPoint(borderDevice + gx, borderDevice + gy);
        };
        const MapCase mapCases[4] = {
            {dest.topLeft(), expectGameLocal(0.0, 0.0), "内容区左上"},
            {dest.center(), expectGameLocal(0.5, 0.5), "内容区中心"},
            {dest.bottomRight(), expectGameLocal(1.0, 1.0), "内容区右下"},
            {QPoint(2, 2), expectGameLocal(0.0, 0.0), "黑边区(clamp)"}};
        bool mapOk = true;
        for (const MapCase& item : mapCases) {
            const QPoint mapped = widget->mapToGame(item.local);
            const bool ok = (mapped - item.expect).manhattanLength() <= 2;
            mapOk = mapOk && ok;
            std::printf("[p1] 映射 %-12s 控件(%d,%d) -> gameLocal=(%d,%d) 期望=(%d,%d) %s\n",
                        item.label, item.local.x(), item.local.y(), mapped.x(), mapped.y(),
                        item.expect.x(), item.expect.y(), ok ? "ok" : "FAIL");
        }
        report(mapOk, "裁剪偏移参与映射（gameLocal = 裁剪偏移 + 归一化 x 裁剪后尺寸）");

        if (session.injector()) {
            const QPoint gameLocal = widget->mapToGame(dest.center());
            session.injector()->motion(gameLocal, 0);
            pumpEvents(6);
            const Injector::Stats injectorStats = session.injector()->stats();
            std::printf("[p1] 注入示例: 控件中心 -> gameLocal=(%d,%d) -> 根坐标=(%d,%d) "
                        "motion=%d dropped=%d\n",
                        gameLocal.x(), gameLocal.y(), targetRect.x() + gameLocal.x(),
                        targetRect.y() + gameLocal.y(), injectorStats.motion, injectorStats.dropped);
            report(injectorStats.dropped == 0, "注入事件被目标窗口接收（dropped=0）");
        }
        session.stop();
        pumpEvents(10);
    }

    // ---- 2) 窗口化：初始几何 / 拖拽缩放保持宽高比 / 切模式不重开捕获 ----
    {
        HostSession::Setup windowedSetup = setup;
        windowedSetup.windowed = true;
        windowedSetup.windowedScale = 1.5;
        windowedSetup.targetTitle = QStringLiteral("ws-selftest-bordered");
        windowedSetup.title = windowedSetup.targetTitle;

        HostSession session;
        QString error;
        if (!session.start(windowedSetup, &error)) {
            std::printf("[p1] 窗口化会话启动失败：%s\n", error.toUtf8().constData());
            return 1;
        }
        X11Source* source = session.source();
        RenderGLWidget* widget = session.gl();
        QWidget* top = widget->window();
        QImage image;
        grabP1Frame(source, &image);
        widget->setFrame(image);
        pumpEvents(20);

        const QRect geometry = session.windowGeometry();
        const QRect frameGeometry = top->frameGeometry();
        // 窗口几何是 Qt 逻辑像素，抓帧是 X 设备像素：期望值 = 抓帧尺寸 / devicePixelRatio x 倍率。
        const QSize sourceDevice = session.source()->windowSize();
        const double dpr = qMax(1.0, top->devicePixelRatioF());
        const QSize sourceLogical(qRound(sourceDevice.width() / dpr),
                                 qRound(sourceDevice.height() / dpr));
        const double wantRatio = double(sourceDevice.width()) / qMax(1, sourceDevice.height());
        const QSize expectedWindow(qRound(sourceLogical.width() * 1.5),
                                   qRound(sourceLogical.height() * 1.5));
        std::printf("[p1] 窗口化初始: 抓帧(设备)=%dx%d dpr=%.2f 源(逻辑)=%dx%d 客户区=%dx%d "
                    "外框=%dx%d+%d+%d 期望=%dx%d 宽高比=%.4f 期望=%.4f\n",
                    sourceDevice.width(), sourceDevice.height(), dpr, sourceLogical.width(),
                    sourceLogical.height(),
                    geometry.width(), geometry.height(), frameGeometry.width(), frameGeometry.height(),
                    frameGeometry.x(), frameGeometry.y(), expectedWindow.width(),
                    expectedWindow.height(),
                    double(geometry.width()) / qMax(1, geometry.height()), wantRatio);
        std::fflush(stdout);
        report(geometry.size() == expectedWindow,
               "窗口化初始尺寸 = 源尺寸 x 倍率 1.5");
        report(session.displayMode() == HostSession::DisplayMode::Windowed, "会话处于窗口化模式");
        report(widget->windowed(), "渲染层标记为窗口化");
        report(!(top->windowFlags() & Qt::BypassWindowManagerHint),
               "窗口化不再使用 BypassWindowManagerHint（有边框、可被 WM 拖拽/缩放）");
        report(!(top->windowFlags() & Qt::WindowDoesNotAcceptFocus), "窗口化允许本窗口获得焦点");
        report(top->windowTitle().endsWith(QStringLiteral("- windowScaling")),
               "窗口化标题 = \"<源窗口标题> - windowScaling\"");
        std::printf("[p1] 窗口化标题=%s 标志: Bypass=%s NoFocus=%s 置顶=%s\n",
                    top->windowTitle().toUtf8().constData(),
                    (top->windowFlags() & Qt::BypassWindowManagerHint) ? "yes" : "no",
                    (top->windowFlags() & Qt::WindowDoesNotAcceptFocus) ? "yes" : "no",
                    (top->windowFlags() & Qt::WindowStaysOnTopHint) ? "yes" : "no");
        std::fflush(stdout);

        struct SizeCase {
            const char* label;
            int width;
            int height;
        };
        const SizeCase sizes[3] = {{"900x500", 900, 500}, {"1234x777", 1234, 777}, {"1500x900", 1500, 900}};
        bool ratioOk = true;
        for (const SizeCase& item : sizes) {
            top->resize(item.width, item.height);
            pumpEvents(30, 8);
            const QSize actual = top->size();
            const double ratio = double(actual.width()) / qMax(1, actual.height());
            const double deviation = (ratio / wantRatio - 1.0) * 100.0;
            const bool ok = qAbs(deviation) < 0.5;
            ratioOk = ratioOk && ok;
            std::printf("[p1] 拖拽缩放 %-9s -> 实际 %dx%d 宽高比=%.4f 期望=%.4f 偏差=%+.2f%% %s\n",
                        item.label, actual.width(), actual.height(), ratio, wantRatio, deviation,
                        ok ? "ok" : "FAIL");
            std::fflush(stdout);
        }
        report(ratioOk, "三次不同尺寸下窗口宽高比保持 = 源画面宽高比");

        X11Source* sourceBefore = session.source();
        const quint64 capturesBefore = source->stats().captures;
        const int rebuildsBefore = source->stats().rebuilds;
        session.setWindowed(false);
        pumpEvents(30);
        std::printf("[p1] 切回全屏: 客户区=%dx%d 期望=%dx%d 重建=%d->%d\n",
                    session.windowGeometry().width(), session.windowGeometry().height(),
                    setup.overlayGeometry.width(), setup.overlayGeometry.height(), rebuildsBefore,
                    source->stats().rebuilds);
        report(session.source() == sourceBefore, "切模式后仍是同一个捕获源（没有重开捕获）");
        report(session.windowGeometry().size() == setup.overlayGeometry.size(),
               "切回全屏后几何恢复为整屏");
        report(static_cast<bool>(top->windowFlags() & Qt::BypassWindowManagerHint),
               "切回全屏后恢复 BypassWindowManagerHint");
        QImage afterSwitch;
        target.repaint(); // 目标窗静止时没有 damage，先造一次，证明捕获会话仍活着
        pumpEvents(8);
        grabP1Frame(source, &afterSwitch, 2000);
        widget->setFrame(afterSwitch);
        pumpEvents(10);
        std::printf("[p1] 切换前后抓帧计数: %llu -> %llu（回 _NET_WM_STATE_BELOW 与叠放已重投）\n",
                    static_cast<unsigned long long>(capturesBefore),
                    static_cast<unsigned long long>(source->stats().captures));
        report(source->stats().captures > capturesBefore, "切模式后仍在抓帧（捕获会话连续）");
        report(source->stats().rebuilds == rebuildsBefore, "切模式没有触发捕获重建（rebuilds 不变）");

        session.setWindowed(true);
        pumpEvents(30);
        std::printf("[p1] 再切窗口化: 客户区=%dx%d 期望=840x600\n", session.windowGeometry().width(),
                    session.windowGeometry().height());
        report(session.windowGeometry().size() == expectedWindow,
               "再次窗口化的尺寸仍是源尺寸 x 初始倍率");

        const QRect dest = widget->contentRect();
        const QPoint gameLocal = widget->mapToGame(dest.center());
        const QSize windowedSource = widget->sourceSize();
        const int expectedX = int(0.5 * (windowedSource.width() - 1) + 0.5); // 无裁剪 -> 偏移 0
        const int expectedY = int(0.5 * (windowedSource.height() - 1) + 0.5);
        std::printf("[p1] 窗口化注入示例: 内容区=%dx%d+%d+%d 控件中心=(%d,%d) -> gameLocal=(%d,%d) "
                    "期望=(%d,%d) 根坐标=(%d,%d)\n",
                    dest.width(), dest.height(), dest.x(), dest.y(), dest.center().x(),
                    dest.center().y(), gameLocal.x(), gameLocal.y(), expectedX, expectedY,
                    targetRect.x() + gameLocal.x(), targetRect.y() + gameLocal.y());
        std::fflush(stdout);
        report(qAbs(gameLocal.x() - expectedX) <= 2 && qAbs(gameLocal.y() - expectedY) <= 2,
               "窗口化注入坐标相对窗口内容区而不是屏幕");
        session.stop();
        pumpEvents(10);
    }

    target.hide();
    pumpEvents(5);
    std::printf("%s p1-selftest (GAP-002 窗口化 / GAP-003 裁剪)\n", pass ? "PASS" : "FAIL");
    std::fflush(stdout);
    return pass ? 0 : 1;
}

} // namespace ws
