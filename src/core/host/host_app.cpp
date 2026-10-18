#include "host_app.h"

#include "alignment_names.h"
#include "capture.h"
#include "host_session.h"
#include "hotkeys.h"
#include "injector.h"
#include "render_view.h"
#include "x11_source.h"

#include "parser.h"
#include "profile_matcher.h"
#include "settings.h"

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
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace ws {
namespace {

std::atomic<bool> g_quit{false};
X11Source* g_emergencySource = nullptr;

void handleQuitSignal(int)
{
    g_quit.store(true);
}

void handleFatalSignal(int signalNumber)
{
    static std::atomic<bool> inHandler{false};
    if (!inHandler.exchange(true) && g_emergencySource != nullptr) {
        g_emergencySource->emergencyRestore();
    }
    std::signal(signalNumber, SIG_DFL);
    std::raise(signalNumber);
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

bool usableWindow(const XWindowItem& window, const QSize& screen)
{
    if (!window.isViewable || window.width < 320 || window.height < 200) {
        return false;
    }
    if (window.width >= screen.width() && window.height >= screen.height()) {
        return false;
    }
    const QString windowClass = window.winClass.toLower();
    return !window.title.trimmed().isEmpty() || windowClass.contains(QLatin1String("wine"))
           || windowClass.contains(QLatin1String("proton"));
}

unsigned long autoPickWindow(X11CaptureEngine& capture)
{
    const auto windows = capture.listWindows();
    const QSize screen = QGuiApplication::primaryScreen()->geometry().size();
    const unsigned long active = capture.getActiveWindow();
    unsigned long best = 0;
    long long bestArea = 0;
    for (const auto& window : windows) {
        if (!usableWindow(window, screen)) {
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

unsigned long pickTargetWindow(X11CaptureEngine& capture)
{
    return autoPickWindow(capture);
}

void installSignalHandlers()
{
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
    g_emergencySource = source;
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

    unsigned long target = 0;
    if (!options.window.isEmpty()) {
        bool ok = false;
        target = parseWinSpec(options.window, &ok);
        if (!ok) {
            target = probe.findWindowByTitle(options.window);
        }
    } else {
        target = autoPickWindow(probe);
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
    ws::settings::AppSettings appSettings;
    if (QFileInfo::exists(ws::settings::settingsFilePath())) {
        QString settingsError;
        if (!ws::settings::loadSettings(&appSettings, &settingsError) && !settingsError.isEmpty()) {
            std::fprintf(stderr, "ws: %s\n", settingsError.toUtf8().constData());
        }
    } else {
        appSettings = ws::settings::defaultSettings();
    }
    const ws::settings::WindowIdentity identity = ws::settings::queryWindowIdentity(target);
    const ws::settings::Profile& profile =
        ws::settings::profileFor(appSettings, identity.winClass, identity.processName);
    magpiefx::OutputAlignment alignment = magpiefx::OutputAlignment::Center;
    if (!ws::outputAlignmentFromSetting(profile.outputAlignment, &alignment)) {
        alignment = magpiefx::OutputAlignment::Center;
        std::fprintf(stderr, "ws: 配置档「%s」的输出对齐 '%s' 无法识别，已回退 center\n",
                     profile.name.toUtf8().constData(),
                     profile.outputAlignment.toUtf8().constData());
    }

    HostSession::Setup setup;
    setup.target = target;
    setup.targetRect = targetRect;
    setup.overlayGeometry = QGuiApplication::primaryScreen()->geometry();
    setup.title = QStringLiteral("windowScaling ws");
    setup.chain = config.chain;
    setup.chainName = QStringLiteral("默认");
    setup.modes = buildModeList(config);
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

    HostSession session;
    QString error;
    if (!session.start(setup, &error)) {
        std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
        return 3;
    }
    session.source()->setDamageEnabled(!options.noDamage);
    session.gl()->setHudVisible(options.hud);
    setEmergencySource(session.source());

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
        if (session.injector()) {
            session.injector()->focusGame();
            session.injector()->drain();
        }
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

    setEmergencySource(nullptr);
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

    HostSession::Setup setup;
    setup.target = targetId;
    setup.targetRect = targetRect;
    setup.overlayGeometry = QRect(360, 200, 960, 640);
    setup.title = QStringLiteral("ws-selftest-overlay");
    setup.chain = config.chain;
    setup.chainName = QStringLiteral("默认");
    setup.modes = buildModeList(config);

    HostSession session;
    QString error;
    if (!session.start(setup, &error)) {
        std::printf("FAIL selftest: %s\n", error.toUtf8().constData());
        std::fflush(stdout);
        return 1;
    }
    session.source()->setDamageEnabled(!options.noDamage);
    session.gl()->setHudVisible(options.hud);
    setEmergencySource(session.source());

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
    QTimer::singleShot(2700, &target, [&] {
        HostSession* active = &session;
        active->cycleMode();
        active->cycleMode();
        modesWired = chainChanges == 2 && active->currentChainName() == QLatin1String("Bilinear");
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

        setEmergencySource(nullptr);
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

} // namespace ws