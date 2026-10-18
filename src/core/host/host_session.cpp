#include "host_session.h"

#include "hotkeys.h"
#include "injector.h"
#include "render_view.h"
#include "screenshot.h"
#include "shortcuts.h"
#include "state_guard.h"
#include "x11_source.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QImage>
#include <QSocketNotifier>
#include <QTimer>
#include <QWidget>

#include <unistd.h>

#include <cstdio>

namespace {

void applyOverlayFlags(QWidget& widget)
{
    widget.setWindowFlags(Qt::Window | Qt::BypassWindowManagerHint | Qt::WindowStaysOnTopHint
                          | Qt::WindowDoesNotAcceptFocus);
}

} // namespace

HostSession::HostSession(QObject* parent)
    : QObject(parent)
{
}

HostSession::~HostSession()
{
    stop();
}

RenderGLWidget* HostSession::gl() const
{
    return m_view ? m_view->gl() : nullptr;
}

bool HostSession::start(const Setup& setup, QString* error)
{
    if (m_running) {
        return true;
    }
    m_stopped = false;

    m_injector = std::make_unique<Injector>();
    if (!m_injector->open()) {
        if (error) {
            *error = QStringLiteral("无法打开 Injector 的 X 连接");
        }
        stop();
        return false;
    }
    m_injector->setTarget(setup.target, setup.targetRect);

    m_source = std::make_unique<X11Source>();
    if (!m_source->open(nullptr)) {
        if (error) {
            *error = QStringLiteral("捕获源初始化失败：%1").arg(m_source->lastError());
        }
        stop();
        return false;
    }
    if (!m_source->setTarget(setup.target)) {
        if (error) {
            *error = QStringLiteral("捕获目标 0x%1 失败：%2")
                         .arg(setup.target, 0, 16)
                         .arg(m_source->lastError());
        }
        stop();
        return false;
    }

    m_hotkeys = std::make_unique<Hotkeys>();
    m_hotkeys->open();
    m_hotkeyError = m_hotkeys->lastError();

    m_targetId = setup.target;
    m_view = new RenderView();
    applyOverlayFlags(*m_view);
    m_view->setGeometry(setup.overlayGeometry);
    m_view->setWindowTitle(setup.title);
    m_view->show();
    m_overlayId = static_cast<unsigned long>(m_view->winId());

    m_injector->restackAbove(m_overlayId);
    m_injector->pressBelow();
    m_keysGrabbed = m_injector->grabKeys();
    m_grabError = m_injector->takeError();
    m_injector->focusGame();

    m_modes = setup.modes;
    m_activeMode = -1;
    applyChain(setup.chain, setup.chainName);

    RenderGLWidget* widget = m_view->gl();

    // ---- GAP-005 / GAP-004 / GAP-009：CLI 与 GUI 两条路径都经 Setup 生效 ----
    widget->setOutputAlignment(setup.alignment);
    widget->setFrameRateLimit(setup.frameRateLimitEnabled, setup.maxFrameRate);
    widget->setToolbarState(setup.toolbarState);
    std::printf("[host] 渲染层: 对齐=%s 限帧=%s 工具栏=%s\n",
                magpiefx::outputAlignmentName(setup.alignment).toUtf8().constData(),
                setup.frameRateLimitEnabled
                    ? QStringLiteral("%1 fps").arg(qBound(10, setup.maxFrameRate, 1000))
                          .toUtf8()
                          .constData()
                    : "off",
                toolbarStateName(setup.toolbarState));

    // ---- GAP-007：触控 ----
    m_touchEnabled = setup.touchEnabled;
    m_injector->enableTouch(m_touchEnabled);
    widget->setTouchEnabled(m_touchEnabled);
    std::printf("[host] 触控映射: %s\n", m_touchEnabled ? "开" : "关");

    // ---- GAP-008：截图参数 ----
    m_screenshotDirectory = setup.screenshotDirectory;
    m_screenshotTemplate = setup.screenshotTemplate;
    m_screenshotTitle = setup.screenshotTitle.isEmpty() ? setup.title : setup.screenshotTitle;
    m_screenshotProcess = setup.screenshotProcess;

    QObject::connect(widget, &RenderGLWidget::pointerMoved, this,
                     [this](const QPoint& point, unsigned int state) {
                         if (m_injector) {
                             m_injector->motion(point, state);
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::pointerButton, this,
                     [this](int button, bool pressed, const QPoint& point, unsigned int state) {
                         if (m_injector) {
                             m_injector->button(button, pressed, point, state);
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::pointerWheel, this,
                     [this](int notches, bool up, const QPoint& point, unsigned int state) {
                         if (m_injector) {
                             m_injector->wheel(notches, up, point, state);
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::touchPhase, this,
                     [this](int phase, const QPoint& point) {
                         if (!m_touchEnabled || !m_injector) {
                             return;
                         }
                         switch (phase) {
                         case 0:
                             m_injector->touchDown(point);
                             break;
                         case 1:
                             m_injector->touchMotion(point);
                             break;
                         case 2:
                             m_injector->touchUp(point);
                             break;
                         default:
                             break;
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::screenshotRequested, this,
                     &HostSession::takeScreenshot);

    QObject::connect(m_injector.get(), &Injector::escPressed, this, [this] {
        if (m_quitOnEscape) {
            QCoreApplication::quit();
        } else {
            emit stopRequested();
        }
    });
    QObject::connect(m_injector.get(), &Injector::hudToggleRequested, this,
                     &HostSession::toggleHud);
    QObject::connect(m_hotkeys.get(), &Hotkeys::modeCycled, this, &HostSession::cycleMode);
    QObject::connect(m_hotkeys.get(), &Hotkeys::scalingToggled, this, &HostSession::toggleScale);

    // ---- GAP-006：真正的全局热键注册（ws::Shortcuts，自有 Display 连接）----
    applyShortcuts(setup.shortcuts);

    auto* injectorNotifier = new QSocketNotifier(m_injector->fd(), QSocketNotifier::Read, this);
    QObject::connect(injectorNotifier, &QSocketNotifier::activated, this,
                     [this] { m_injector->drain(); });
    m_injectorNotifier = injectorNotifier;

    if (m_hotkeys->fd() >= 0) {
        auto* hotkeyNotifier = new QSocketNotifier(m_hotkeys->fd(), QSocketNotifier::Read, this);
        QObject::connect(hotkeyNotifier, &QSocketNotifier::activated, this,
                         [this] { m_hotkeys->drain(); });
        m_hotkeyNotifier = hotkeyNotifier;
    }

    auto* watchdog = new QTimer(this);
    watchdog->setInterval(250);
    QObject::connect(watchdog, &QTimer::timeout, this, &HostSession::checkTarget);
    watchdog->start();
    m_watchdog = watchdog;

    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { stop(); });

    writeActiveState();
    m_running = true;
    return true;
}

void HostSession::applyShortcuts(const ws::settings::Shortcuts& shortcuts)
{
    if (!m_shortcuts) {
        m_shortcuts = std::make_unique<ws::Shortcuts>();
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::registrationFailed, this,
                         [this](const QString& name, const QString& combo,
                                const QString& reason) {
                             std::fprintf(stderr, "ws: 热键注册失败 %s=%s：%s\n",
                                          name.toUtf8().constData(), combo.toUtf8().constData(),
                                          reason.toUtf8().constData());
                             emit shortcutFailed(name, combo, reason);
                         });
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::scaleFullscreen, this,
                         [this] { stopFromShortcut(QStringLiteral("全屏放大/停止")); });
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::scaleWindowed, this, [this] {
            std::fprintf(stderr, "ws: 窗口化放大尚未实现（GAP-002），热键暂按「停止」处理\n");
            stopFromShortcut(QStringLiteral("窗口化放大（未实现，复用停止）"));
        });
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::toggleToolbar, this,
                         &HostSession::cycleToolbar);
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::takeScreenshot, this,
                         &HostSession::takeScreenshot);
    }

    m_shortcuts->open();
    QStringList warnings;
    m_shortcuts->apply(shortcuts, &warnings);

    // 证据：逐个打印真实注册结果（组合键文本 + keycode/修饰位 + 结果）。
    m_shortcutReport.clear();
    m_shortcutFailures = 0;
    int okCount = 0;
    const QVector<ws::ShortcutRegistration> regs = m_shortcuts->registrations();
    for (const ws::ShortcutRegistration& reg : regs) {
        if (reg.ok()) {
            ++okCount;
            m_shortcutReport << QStringLiteral("%1=%2 [ok keycode=%3 mods=0x%4]")
                                    .arg(reg.name, reg.combo)
                                    .arg(int(reg.keycode))
                                    .arg(reg.modifiers, 0, 16);
            std::printf("[hotkey] %-16s = %-14s ok  keycode=%-3d modifiers=0x%x\n",
                        reg.name.toUtf8().constData(), reg.combo.toUtf8().constData(),
                        int(reg.keycode), reg.modifiers);
        } else {
            ++m_shortcutFailures;
            m_shortcutReport << QStringLiteral("%1=%2 [失败: %3]")
                                    .arg(reg.name, reg.combo, reg.error);
            std::fprintf(stderr, "[hotkey] %-16s = %-14s 失败：%s\n",
                         reg.name.toUtf8().constData(), reg.combo.toUtf8().constData(),
                         reg.error.toUtf8().constData());
        }
    }
    std::printf("[hotkey] 注册 %d/%d 成功（冲突 %d）X 连接 fd=%d\n", okCount, int(regs.size()),
                m_shortcutFailures, m_shortcuts->fd());
    std::fflush(stdout);
    for (const QString& warning : warnings) {
        std::fprintf(stderr, "ws: %s\n", warning.toUtf8().constData());
    }
}

void HostSession::setTouchEnabled(bool on)
{
    m_touchEnabled = on;
    if (m_injector) {
        m_injector->enableTouch(on);
    }
    if (RenderGLWidget* widget = gl()) {
        widget->setTouchEnabled(on);
    }
    std::printf("[touch] 映射%s\n", on ? "已开启" : "已关闭");
    std::fflush(stdout);
}

void HostSession::cycleToolbar()
{
    RenderGLWidget* widget = gl();
    if (!widget) {
        return;
    }
    ToolbarState next = ToolbarState::Always;
    switch (widget->toolbarState()) {
    case ToolbarState::Off:
        next = ToolbarState::Always;
        break;
    case ToolbarState::Always:
        next = ToolbarState::AutoHide;
        break;
    case ToolbarState::AutoHide:
        next = ToolbarState::Off;
        break;
    }
    widget->setToolbarState(next);
    std::printf("[toolbar] 热键循环 -> %s\n", toolbarStateName(next));
    std::fflush(stdout);
    emit toolbarStateChanged(QString::fromLatin1(toolbarStateName(next)));
}

void HostSession::stopFromShortcut(const QString& what)
{
    std::printf("[hotkey] %s -> 结束本次放大\n", what.toUtf8().constData());
    std::fflush(stdout);
    if (m_quitOnEscape) {
        QCoreApplication::quit();
    } else {
        emit stopRequested();
    }
}

void HostSession::takeScreenshot()
{
    RenderGLWidget* widget = gl();
    if (!widget) {
        const QString message = QStringLiteral("放大窗不存在，无法截屏");
        std::fprintf(stderr, "ws: %s\n", message.toUtf8().constData());
        emit screenshotFailed(message);
        return;
    }
    const QImage frame = widget->takeOutputFrame();
    if (frame.isNull()) {
        const QString message = QStringLiteral("取最终渲染纹理失败（空帧）");
        std::fprintf(stderr, "ws: %s\n", message.toUtf8().constData());
        emit screenshotFailed(message);
        return;
    }
    const ws::ScreenshotResult result = ws::Screenshot::save(
        frame, m_screenshotDirectory, m_screenshotTemplate, m_screenshotTitle, m_screenshotProcess);
    if (!result.ok()) {
        std::fprintf(stderr, "ws: 截图失败：%s\n", result.error.toUtf8().constData());
        emit screenshotFailed(result.error);
        return;
    }
    std::printf("[screenshot] %s  %dx%d  %s\n", result.path.toUtf8().constData(), frame.width(),
                frame.height(),
                result.note.isEmpty() ? "" : result.note.toUtf8().constData());
    std::fflush(stdout);
    emit screenshotSaved(result.path);
}

void HostSession::writeActiveState()
{
    // DEBT-001：进程被 SIGKILL 时靠这个文件在下次启动清理 BELOW。
    ws::ActiveScaleState state;
    state.windowId = m_targetId;
    state.belowSet = true; // pressBelow() 已在 start() 中执行
    state.pid = static_cast<qint64>(::getpid());
    state.startedAt = QDateTime::currentDateTime().toString(Qt::ISODate);
    if (m_shortcuts) {
        for (const ws::ShortcutRegistration& reg : m_shortcuts->registrations()) {
            if (reg.ok()) {
                state.keys << QStringLiteral("%1=%2").arg(reg.name, reg.combo);
            }
        }
    }
    state.keys << QStringLiteral("injector:Esc/F1/F2/F3");
    QString error;
    if (!ws::writeActiveScaleState(state, &error)) {
        std::fprintf(stderr, "ws: 写入残留状态文件失败：%s\n", error.toUtf8().constData());
        return;
    }
    m_stateWritten = true;
    std::printf("[state] 已记录残留状态 %s（目标窗 0x%lx）\n",
                ws::activeScaleStatePath().toUtf8().constData(), state.windowId);
    std::fflush(stdout);
}

void HostSession::clearActiveState()
{
    if (!m_stateWritten) {
        return;
    }
    m_stateWritten = false;
    if (ws::clearActiveScaleState()) {
        std::printf("[state] 已清除残留状态 %s\n", ws::activeScaleStatePath().toUtf8().constData());
    } else {
        std::fprintf(stderr, "ws: 清除残留状态文件失败：%s\n",
                     ws::activeScaleStatePath().toUtf8().constData());
    }
    std::fflush(stdout);
}

void HostSession::applyChain(const QVector<ws::ChainEntry>& chain, const QString& modeName)
{
    m_chain = chain;
    m_modeName = modeName;
    m_chainName = ws::chainToString(chain);
    RenderGLWidget* widget = gl();
    if (widget) {
        QStringList warnings;
        widget->setChain(ws::toEffectOptions(chain, &warnings), m_chainName);
        widget->setModeName(m_modeName);
        for (const QString& warning : warnings) {
            std::fprintf(stderr, "ws: GAP-001 %s\n", warning.toUtf8().constData());
        }
    }
    emit chainChanged(m_modeName, m_chainName);
}

void HostSession::cycleMode()
{
    if (m_modes.isEmpty() || !m_view) {
        return;
    }
    m_activeMode = (m_activeMode + 1) % m_modes.size();
    const ws::Mode& mode = m_modes.at(m_activeMode);
    applyChain(mode.chain, mode.name);
}

void HostSession::toggleScale()
{
    RenderGLWidget* widget = gl();
    if (!widget) {
        return;
    }
    widget->setScaleMode(widget->scaleMode() == RenderGLWidget::ScaleMode::Fit
                             ? RenderGLWidget::ScaleMode::Integer
                             : RenderGLWidget::ScaleMode::Fit);
    emit scaleModeChanged(widget->scaleMode() == RenderGLWidget::ScaleMode::Integer
                              ? QStringLiteral("Integer")
                              : QStringLiteral("Fit"));
}

void HostSession::checkTarget()
{
    if (!m_running || !m_source) {
        return;
    }
    if (!m_source->isTargetAlive()) {
        m_running = false;
        emit targetLost();
        if (m_quitOnEscape) {
            QCoreApplication::quit();
        } else {
            emit stopRequested();
        }
    }
}

void HostSession::toggleHud()
{
    RenderGLWidget* widget = gl();
    if (widget) {
        widget->setHudVisible(!widget->hudVisible());
    }
}

void HostSession::closeOverlay()
{
    if (!m_view) {
        return;
    }
    m_view->hide();
    QCoreApplication::processEvents();
    delete m_view;
    m_view = nullptr;
    m_overlayId = 0;
    QCoreApplication::processEvents();
}

void HostSession::stop()
{
    if (m_stopped) {
        return;
    }
    m_stopped = true;
    m_running = false;

    delete m_injectorNotifier;
    m_injectorNotifier = nullptr;
    delete m_hotkeyNotifier;
    m_hotkeyNotifier = nullptr;
    delete m_watchdog;
    m_watchdog = nullptr;

    closeOverlay();

    if (m_injector) {
        m_injector->enableTouch(false);
        m_injector->releaseBelow();
        m_injector->close();
        m_injector.reset();
    }
    if (m_shortcuts) {
        // 析构会自动 ungrab；这里显式关掉，保证「停止后按键立刻回到桌面」。
        m_shortcuts->close();
        m_shortcuts.reset();
    }
    if (m_hotkeys) {
        m_hotkeys->close();
        m_hotkeys.reset();
    }
    if (m_source) {
        m_source->releaseTarget();
        m_source->close();
        m_source.reset();
    }

    clearActiveState();
}
