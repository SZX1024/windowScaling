#include "host_session.h"

#include "hotkeys.h"
#include "injector.h"
#include "input_mapping.h"
#include "overlay_shape.h"
#include "pointer_tracker.h"
#include "render_view.h"
#include "screenshot.h"
#include "shortcuts.h"
#include "state_guard.h"
#include "x11_source.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QScreen>
#include <QSocketNotifier>
#include <QGuiApplication>
#include <QImage>
#include <QScreen>
#include <QSocketNotifier>
#include <QTimer>
#include <QWidget>

#include <unistd.h>

#include <cmath>
#include <cstdio>

namespace {

//! 全屏：无边框 + 绕过 WM + 不接收焦点（游戏始终持焦点，Live2D/动画不停）。
Qt::WindowFlags fullscreenFlags()
{
    return Qt::Window | Qt::BypassWindowManagerHint | Qt::WindowStaysOnTopHint
           | Qt::WindowDoesNotAcceptFocus;
}

//! 窗口化（GAP-002）：普通带边框、可拖拽、可缩放、允许获得焦点的置顶窗口。
//! 不再带 BypassWindowManagerHint（那样没有边框也没有 WM 拖拽/缩放），
//! 也不带 WindowDoesNotAcceptFocus（用户要拖窗口、点工具栏）。
Qt::WindowFlags windowedFlags()
{
    return Qt::Window | Qt::WindowStaysOnTopHint | Qt::WindowTitleHint | Qt::WindowSystemMenuHint
           | Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint;
}

QString describeFlags(const QWidget& widget)
{
    const Qt::WindowFlags flags = widget.windowFlags();
    QStringList parts;
    parts << ((flags & Qt::BypassWindowManagerHint) ? QStringLiteral("BypassWM")
                                                    : QStringLiteral("WM管理"));
    parts << ((flags & Qt::WindowDoesNotAcceptFocus) ? QStringLiteral("不接受焦点")
                                                     : QStringLiteral("可获焦点"));
    parts << ((flags & Qt::WindowStaysOnTopHint) ? QStringLiteral("置顶") : QStringLiteral("-"));
    return parts.join(QLatin1Char('|'));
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

    // Qt 逻辑像素 -> X 物理像素的换算系数（Xwayland 下 Qt 报 1.25）。
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        m_renderDpr = qMax(1.0, screen->devicePixelRatio());
    }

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

    // ---- GAP-003：裁剪在捕获层生效（帧尺寸 = 窗口尺寸 - 四边）----
    m_targetId = setup.target;
    m_targetSize = setup.targetRect.size();
    m_cropMargins = setup.cropMargins;
    m_source->setCropMargins(m_cropMargins);
    if (!m_cropMargins.isNull()) {
        std::printf("[crop] 已启用裁剪 左=%d 上=%d 右=%d 下=%d -> 窗口 %dx%d 裁成 %dx%d"
                    "（重建次数=%d）\n",
                    m_cropMargins.left(), m_cropMargins.top(), m_cropMargins.right(),
                    m_cropMargins.bottom(), m_targetSize.width(), m_targetSize.height(),
                    qMax(1, m_targetSize.width() - m_cropMargins.left() - m_cropMargins.right()),
                    qMax(1, m_targetSize.height() - m_cropMargins.top() - m_cropMargins.bottom()),
                    m_source->stats().rebuilds);
        std::fflush(stdout);
    }

    // ---- GAP-002：窗口按模式创建（窗口化 = 普通带边框窗口）----
    m_fullscreenGeometry = setup.overlayGeometry;
    m_targetTitle = setup.targetTitle.isEmpty() ? setup.title : setup.targetTitle;
    m_windowedScale = setup.windowedScale;
    m_view = new RenderView();
    m_view->gl()->setCropMargins(m_cropMargins);
    applyDisplayMode(setup.windowed);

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

    // 真实输入层（portal）下这些信号不再注入合成事件：物理设备本身就在游戏窗口上，
    // 再注入一遍会让接收方看到「同一时刻两套事件」（BUG-001 的成因之一）。
    QObject::connect(widget, &RenderGLWidget::pointerMoved, this,
                     [this](const QPoint& point, unsigned int state) {
                         if (m_backend != ws::input::Backend::Synthetic) {
                             return;
                         }
                         if (m_injector) {
                             m_injector->motion(point, state);
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::pointerButton, this,
                     [this](int button, bool pressed, const QPoint& point, unsigned int state) {
                         if (m_backend != ws::input::Backend::Synthetic || !m_injector) {
                             return;
                         }
                         if (qEnvironmentVariableIsSet("WS_INPUT_DEBUG")) {
                             std::fprintf(stderr,
                                          "[inject] button=%d pressed=%d gameLocal=(%d,%d) 模式=%s "
                                          "内容区=%dx%d+%d+%d\n",
                                          button, pressed ? 1 : 0, point.x(), point.y(),
                                          m_windowed ? "窗口化" : "全屏",
                                          gl() ? gl()->contentRect().width() : 0,
                                          gl() ? gl()->contentRect().height() : 0,
                                          gl() ? gl()->contentRect().x() : 0,
                                          gl() ? gl()->contentRect().y() : 0);
                             std::fflush(stderr);
                         }
                         m_injector->button(button, pressed, point, state);
                     });
    QObject::connect(widget, &RenderGLWidget::pointerWheel, this,
                     [this](int notches, bool up, const QPoint& point, unsigned int state) {
                         if (m_backend != ws::input::Backend::Synthetic) {
                             return;
                         }
                         if (m_injector) {
                             m_injector->wheel(notches, up, point, state);
                         }
                     });
    QObject::connect(widget, &RenderGLWidget::touchPhase, this,
                     [this](int phase, const QPoint& point) {
                         if (!m_touchEnabled || !m_injector) {
                             return;
                         }
                         if (qEnvironmentVariableIsSet("WS_INPUT_DEBUG")) {
                             std::fprintf(stderr,
                                          "[inject] touch phase=%d gameLocal=(%d,%d) 模式=%s "
                                          "内容区=%dx%d+%d+%d 源画面(含裁剪)=%dx%d\n",
                                          phase, point.x(), point.y(),
                                          m_windowed ? "窗口化" : "全屏",
                                          gl() ? gl()->contentRect().width() : 0,
                                          gl() ? gl()->contentRect().height() : 0,
                                          gl() ? gl()->contentRect().x() : 0,
                                          gl() ? gl()->contentRect().y() : 0,
                                          gl() ? gl()->sourceSize().width() : 0,
                                          gl() ? gl()->sourceSize().height() : 0);
                             std::fflush(stderr);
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
    // GAP-002：工具栏第五个按钮 = 全屏 <-> 窗口化
    QObject::connect(widget, &RenderGLWidget::windowedToggleRequested, this,
                     &HostSession::toggleDisplayMode);
    // GAP-002 焦点策略：窗口化时本窗口可以获得焦点（拖窗/点工具栏），但指针只要进到画面区域，
    // 就把键盘交还游戏（与全屏同一策略：Injector::focusGame 只在焦点不在游戏时才 XSetInputFocus）。
    // 不在每次 motion 里做，避免 BUG-002 里的跟手性退化——只在跨入画面区域那一刻做一次。
    QObject::connect(widget, &RenderGLWidget::pointerEnteredContent, this, [this] {
        m_pointerInContent = true;
        if (m_windowed && m_injector) {
            m_injector->focusGame();
        }
    });
    QObject::connect(widget, &RenderGLWidget::pointerLeftContent, this, [this] {
        m_pointerInContent = false;
    });

    QObject::connect(m_injector.get(), &Injector::escPressed, this, [this] {
        if (m_quitOnEscape) {
            requestQuit();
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
    QObject::connect(injectorNotifier, &QSocketNotifier::activated, this, [this] {
        if (m_injector) { // stop() 已把注入器关掉：绝不 deref 空 unique_ptr
            m_injector->drain();
        }
    });
    m_injectorNotifier = injectorNotifier;

    if (m_hotkeys->fd() >= 0) {
        auto* hotkeyNotifier = new QSocketNotifier(m_hotkeys->fd(), QSocketNotifier::Read, this);
        QObject::connect(hotkeyNotifier, &QSocketNotifier::activated, this, [this] {
            if (m_hotkeys) {
                m_hotkeys->drain();
            }
        });
        m_hotkeyNotifier = hotkeyNotifier;
    }

    auto* watchdog = new QTimer(this);
    watchdog->setInterval(250);
    QObject::connect(watchdog, &QTimer::timeout, this, &HostSession::checkTarget);
    watchdog->start();
    m_watchdog = watchdog;

    QObject::connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { stop(); });

    // ---- 真实输入层：portal(EIS) 优先，失败自动回退 synthetic ----
    m_inputPreference = setup.inputBackend.trimmed().isEmpty() ? QStringLiteral("auto")
                                                              : setup.inputBackend;
    m_portalRestoreToken = setup.portalRestoreToken;
    m_inputTrace = setup.inputTrace;
    startInputLayer();

    writeActiveState();
    m_running = true;
    return true;
}

QSize HostSession::contentSourceSize() const
{
    if (m_source) {
        const QSize cropped = m_source->croppedSize();
        if (!cropped.isEmpty()) {
            return cropped;
        }
    }
    if (m_targetSize.isEmpty()) {
        return QSize(1280, 720);
    }
    return QSize(qMax(1, m_targetSize.width() - m_cropMargins.left() - m_cropMargins.right()),
                 qMax(1, m_targetSize.height() - m_cropMargins.top() - m_cropMargins.bottom()));
}

QSize HostSession::windowedContentSize() const
{
    // 抓帧尺寸是设备像素（X 窗口坐标），而 QWidget 的几何是 Qt 逻辑像素：
    // HiDPI（devicePixelRatio=1.25 等）下必须先换算，否则窗口会比"源窗口 x 倍率"小一档。
    QScreen* screen = QGuiApplication::primaryScreen();
    const QRect avail = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
    const double dpr = screen ? qMax(1.0, screen->devicePixelRatio()) : 1.0;
    const QSize sourceDevice = contentSourceSize();
    const QSize source(qMax(1, int(std::lround(sourceDevice.width() / dpr))),
                       qMax(1, int(std::lround(sourceDevice.height() / dpr))));
    QSize want;
    if (m_windowedScale > 0.0) {
        want = QSize(qRound(source.width() * m_windowedScale),
                     qRound(source.height() * m_windowedScale));
    } else {
        // auto：工作区 3/4 与 源尺寸 x4/3 两个盒子取面积较大者，再按源宽高比等比塞进这个盒子，
        // 这样窗口比例与画面比例天然一致（不会出现"盒子比例 != 画面比例"的扭曲）。
        const QSize byArea(qMax(1, avail.width() * 3 / 4), qMax(1, avail.height() * 3 / 4));
        const QSize bySource(qRound(source.width() * 4.0 / 3.0),
                             qRound(source.height() * 4.0 / 3.0));
        const QSize box = (qint64(byArea.width()) * byArea.height()
                           >= qint64(bySource.width()) * bySource.height())
                              ? byArea
                              : bySource;
        const double k = qMin(double(box.width()) / source.width(),
                              double(box.height()) / source.height());
        want = QSize(qMax(1, int(std::lround(source.width() * k))),
                     qMax(1, int(std::lround(source.height() * k))));
        std::printf("[window] auto 倍率: 工作区 %dx%d -> 3/4 盒子 %dx%d, 源(逻辑) %dx%d -> x4/3 盒子 "
                    "%dx%d, 取 %dx%d\n",
                    avail.width(), avail.height(), byArea.width(), byArea.height(), source.width(),
                    source.height(), bySource.width(), bySource.height(), box.width(), box.height());
    }
    std::printf("[window] 窗口化尺寸: 抓帧(设备像素)=%dx%d 逻辑=%.2f -> 源(逻辑)=%dx%d x 倍率=%s "
                "-> %dx%d（工作区 %dx%d）\n",
                sourceDevice.width(), sourceDevice.height(), dpr, source.width(), source.height(),
                m_windowedScale > 0.0 ? QString::number(m_windowedScale, 'f', 2).toUtf8().constData()
                                      : "auto",
                want.width(), want.height(), avail.width(), avail.height());
    // 夹到工作区内（等比缩放，不变形）
    const double fit = qMin(1.0, qMin(double(avail.width()) / want.width(),
                                      double(avail.height()) / want.height()));
    if (fit < 1.0) {
        want = QSize(qMax(1, int(std::lround(want.width() * fit))),
                     qMax(1, int(std::lround(want.height() * fit))));
    }
    return want;
}

QRect HostSession::windowGeometry() const
{
    return m_view ? m_view->geometry() : QRect();
}

void HostSession::applyDisplayMode(bool windowed)
{
    if (!m_view) {
        return;
    }
    m_windowed = windowed;

    // 换窗口标志会重建原生窗口句柄（X11 上是新的 X 窗口），Qt 随之重建 GL 上下文；
    // 捕获源（m_source）与效果链配置（m_chain）都不受影响，所以"切模式不重开捕获"成立。
    m_view->setWindowFlags(windowed ? windowedFlags() : fullscreenFlags());
    m_view->setWindowedMode(windowed);
    if (RenderGLWidget* widget = m_view->gl()) {
        widget->setWindowed(windowed);
        widget->setCropMargins(m_cropMargins);
    }

    const QString baseTitle =
        m_targetTitle.isEmpty() ? QStringLiteral("windowScaling") : m_targetTitle;
    if (windowed) {
        const QSize content = windowedContentSize();
        m_view->setAspectConstraint(contentSourceSize());
        const QRect avail = QGuiApplication::primaryScreen()
                                ? QGuiApplication::primaryScreen()->availableGeometry()
                                : QRect(0, 0, 1920, 1080);
        const QPoint at(avail.x() + (avail.width() - content.width()) / 2,
                        avail.y() + (avail.height() - content.height()) / 2);
        m_view->setGeometry(QRect(at, content));
        m_view->setWindowTitle(QStringLiteral("%1 - windowScaling").arg(baseTitle));
    } else {
        m_view->setAspectConstraint(QSize());
        m_view->setGeometry(m_fullscreenGeometry);
        m_view->setWindowTitle(baseTitle);
    }
    m_view->show();

    // 句柄重建后 winId 变了：重投 _NET_WM_STATE_BELOW 与叠放顺序（复用既有 state_guard 路径）。
    const unsigned long overlayId = static_cast<unsigned long>(m_view->winId());
    m_overlayId = overlayId;
    if (m_injector) {
        // 句柄可能被重建：无论 id 是否变化都重投叠放顺序与 _NET_WM_STATE_BELOW，
        // 保证游戏窗口始终在我们的窗口之下、且不会被翻上来。
        m_injector->restackAbove(m_overlayId);
        m_injector->pressBelow();
        if (!windowed) {
            m_injector->focusGame();
        }
    }

    const QRect frame = m_view->frameGeometry();
    std::printf("[window] 模式切换 -> %s 标题=\"%s\" 标志=%s 客户区=%dx%d 外框=%dx%d+%d+%d "
                "宽高比约束=%dx%d 源画面(含裁剪)=%dx%d 倍率=%s overlay=0x%lx\n",
                windowed ? "窗口化" : "全屏", m_view->windowTitle().toUtf8().constData(),
                describeFlags(*m_view).toUtf8().constData(), m_view->width(), m_view->height(),
                frame.width(), frame.height(), frame.x(), frame.y(),
                m_view->aspectConstraint().width(), m_view->aspectConstraint().height(),
                contentSourceSize().width(), contentSourceSize().height(),
                m_windowedScale > 0.0 ? QString::number(m_windowedScale, 'f', 2).toUtf8().constData()
                                      : "auto",
                overlayId);
    {
        const QRect overlayScreen = overlayScreenRect();
        std::printf("[input] overlay 屏幕物理矩形=%dx%d+%d+%d（Qt dpr=%.2f）\n",
                    overlayScreen.width(), overlayScreen.height(), overlayScreen.x(),
                    overlayScreen.y(), m_renderDpr);
    }
    std::fflush(stdout);
}

void HostSession::toggleDisplayMode()
{
    setWindowed(!m_windowed);
}

void HostSession::setWindowed(bool on)
{
    if (!m_view || on == m_windowed) {
        return;
    }
    std::printf("[window] 请求切换: %s -> %s\n", m_windowed ? "窗口化" : "全屏",
                on ? "窗口化" : "全屏");
    std::fflush(stdout);
    applyDisplayMode(on);
    emit displayModeChanged(on);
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
        // GAP-002：窗口化热键不再当"停止"用：运行中在 全屏 <-> 窗口化 之间切换。
        QObject::connect(m_shortcuts.get(), &ws::Shortcuts::scaleWindowed, this, [this] {
            if (!m_view) {
                return;
            }
            const bool toWindowed = !m_windowed;
            std::printf("[hotkey] 窗口化热键 -> 切换到 %s\n", toWindowed ? "窗口化" : "全屏");
            std::fflush(stdout);
            setWindowed(toWindowed);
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
            requestQuit();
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

    // 顺序铁律：先停定时器 / 摘掉 notifier，再关 X Display。
    // 反过来（Display 已关、notifier 还 enabled）就是 PID 292007 那次 XPending 段错误的成因。
    const auto dropNotifier = [](QObject*& slot) {
        if (!slot) {
            return;
        }
        if (auto* notifier = qobject_cast<QSocketNotifier*>(slot)) {
            notifier->setEnabled(false);
        }
        delete slot;
        slot = nullptr;
    };
    dropNotifier(m_injectorNotifier);
    dropNotifier(m_hotkeyNotifier);
    dropNotifier(m_watchdog);

    // 先还原 Shape 输入区域 / 停掉 EIS 会话，再销毁 overlay 窗口。
    stopInputLayer();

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

void HostSession::requestQuit()
{
    // 不能直接 QCoreApplication::quit()：quit() -> QCoreApplication::exit() 会**同步**发射
    // aboutToQuit，而我们连在上面的 stop() 会关掉 Injector / PointerTracker 的 Display。
    // 若调用点正处在 Injector::drain() 的 emit 里，回到 drain 的循环就会对已释放对象/Display
    // 调 XPending（PID 292007 的崩溃栈）。排到下一轮事件循环即可彻底断开这条重入路径。
    QMetaObject::invokeMethod(this, [] { QCoreApplication::quit(); }, Qt::QueuedConnection);
}

// ===== 真实输入层：portal RemoteDesktop.ConnectToEIS + libei 绝对指针 =====================
//
// 分工（设计见 docs/INPUT-CHANNEL-PROBE.md §7）：
//   PointerTracker  用 XI2 原始位移维护「虚拟光标」（原始事件不受窗口路由影响）；
//   OverlayShape    把缩放窗的 X 输入区域置空 -> 物理事件直接落到下面的游戏窗口；
//   PortalInput     每帧把真实指针搬到目标点，于是游戏收到的是**真实**移动事件，
//                   物理点击也直接落在游戏窗口上 —— 不再需要 XSendEvent。
//
// 目标点：
//   游戏模式   = 游戏窗口原点 + 映射后的 gameLocal（物理像素 / EIS 缩放 = 逻辑像素）
//   工具栏模式 = 虚拟光标所在的屏幕坐标（同时把 overlay 输入区域收回工具栏矩形）

QRect HostSession::overlayScreenRect() const
{
    if (!m_view) {
        return QRect();
    }
    // 优先直接问 X：窗口在根窗口坐标系里的物理像素矩形，避免 Qt 逻辑坐标 / dpr 的二次换算。
    if (m_tracker && m_overlayId != 0) {
        const QRect fromX = m_tracker->windowGeometry(m_overlayId);
        if (!fromX.isEmpty()) {
            return fromX;
        }
    }
    const QPoint origin = m_view->mapToGlobal(QPoint(0, 0));
    const QSize size = m_view->size();
    return QRect(int(std::lround(origin.x() * m_renderDpr)),
                 int(std::lround(origin.y() * m_renderDpr)),
                 int(std::lround(size.width() * m_renderDpr)),
                 int(std::lround(size.height() * m_renderDpr)));
}

void HostSession::startInputLayer()
{
    QString preference;
    if (!ws::input::parseBackendPreference(m_inputPreference, &preference)) {
        std::fprintf(stderr, "ws: --input=%s 无法识别（只接受 auto|portal|synthetic），按 auto 处理\n",
                     m_inputPreference.toUtf8().constData());
        preference = QStringLiteral("auto");
    }
    m_inputPreference = preference;

    m_gameRect = m_injector ? m_injector->gameRect() : QRect();

    if (preference == QLatin1String("synthetic")) {
        const ws::input::Resolution resolution = ws::input::resolveBackend(preference, false, QString());
        std::fprintf(stderr, "%s\n", resolution.log.toUtf8().constData());
        m_backend = resolution.backend;
        m_inputBackendName = ws::input::backendName(m_backend);
        if (gl()) {
            gl()->setInputBackendName(m_inputBackendName);
        }
        m_backend = ws::input::Backend::Synthetic;
        emit inputBackendChanged(m_inputBackendName);
        return;
    }

    // ---- 虚拟光标载体 ----
    QString error;
    m_tracker = std::make_unique<PointerTracker>();
    if (!m_tracker->open(&error)) {
        const ws::input::Resolution resolution = ws::input::resolveBackend(
            preference, false, QStringLiteral("XInput2 原始事件不可用：%1").arg(error));
        std::fprintf(stderr, "%s\n", resolution.log.toUtf8().constData());
        m_tracker.reset();
        m_backend = ws::input::Backend::Synthetic;
        m_inputBackendName = ws::input::backendName(m_backend);
        if (gl()) {
            gl()->setInputBackendName(m_inputBackendName);
        }
        emit inputBackendChanged(m_inputBackendName);
        return;
    }
    auto* notifier = new QSocketNotifier(m_tracker->fd(), QSocketNotifier::Read, this);
    QObject::connect(notifier, &QSocketNotifier::activated, this, [this] {
        if (m_tracker) {
            m_tracker->drain(); // 只累积；应用与搬指针统一在 120Hz 定时器里做（合并高频事件）
        }
    });
    m_trackerNotifier = notifier;

    m_shape = std::make_unique<OverlayShape>();
    if (!m_shape->open(&error)) {
        std::fprintf(stderr, "[input] Shape 输入区域不可用：%s（工具栏点击可能被游戏吃掉）\n",
                     error.toUtf8().constData());
        m_shape.reset();
    }

    // ---- portal 会话（异步，失败自动回退）----
    m_portal = std::make_unique<PortalInput>();
    QObject::connect(m_portal.get(), &PortalInput::started, this, &HostSession::onPortalStarted);
    QObject::connect(m_portal.get(), &PortalInput::failed, this, &HostSession::onPortalFailed);
    QObject::connect(m_portal.get(), &PortalInput::acquiredRestoreToken, this,
                     [this](const QString& token) { emit portalRestoreTokenAcquired(token); });

    m_inputTimer = new QTimer(this);
    m_inputTimer->setInterval(8); // ~120Hz（设计：每个渲染帧或固定 120Hz 定时器）
    QObject::connect(m_inputTimer, &QTimer::timeout, this, &HostSession::updateVirtualCursor);

    if (m_backend == ws::input::Backend::Synthetic) {
        m_inputBackendName = ws::input::backendName(m_backend);
        if (gl()) {
            gl()->setInputBackendName(m_inputBackendName);
        }
    }
    m_portalPending = true;
    std::fprintf(stderr, "[input] 正在建立 portal(EIS) 通道；若弹出系统授权框请点【允许】\n");
    m_portal->start(m_portalRestoreToken);
}

void HostSession::onPortalStarted()
{
    m_portalPending = false;
    if (!m_portal) {
        return; // stop() 已经在回调里跑过
    }

    // EIS 绝对坐标是逻辑像素（探测坑 #3）：先标定「逻辑 -> 物理」缩放。
    // 候选集合逐个实测取残差最小者（不再"失败就静默 1.0"，那会在 1.25/2.0 的桌面上按比例偏移）。
    double scale = 0.0;
    double residual = 0.0;
    int candidates = 0;
    m_eisCalibrated = true;
    const QString override = qEnvironmentVariable("WS_EIS_SCALE").trimmed();
    if (!override.isEmpty()) {
        bool ok = false;
        const double value = override.toDouble(&ok);
        if (ok && value > 0.0) {
            scale = value;
            std::fprintf(stderr, "[input] EIS 缩放来自 WS_EIS_SCALE=%.4f（跳过标定）\n", scale);
        }
    }
    if (scale <= 0.0 && m_tracker && m_portal) {
        scale = m_tracker->calibrateScale(m_portal.get(), &residual, &candidates);
        m_eisCalibrated = scale > 0.0;
    }
    if (scale <= 0.0) {
        scale = 1.0;
        m_eisCalibrated = false;
        std::fprintf(stderr,
                     "[input] ⚠ EIS 缩放标定失败（%d 个候选全部超出 2px 容差）：暂按 1.0 继续，"
                     "指针落点可能按桌面缩放偏移；HUD 已标注「坐标可能偏移」"
                     "（可用 WS_EIS_SCALE=1.25 之类手工指定）\n",
                     candidates);
    } else {
        std::fprintf(stderr,
                     "[input] EIS 逻辑/物理缩放标定 = %.4f（候选 %d 个，残差 %.2f px）\n", scale,
                     candidates, residual);
    }
    m_eisScale = scale;
    m_portal->setLogicalScale(m_eisScale);

    if (m_tracker) {
        const QPointF pointer = m_tracker->queryPointer();
        if (pointer.x() >= 0.0) {
            m_tracker->setPosition(pointer);
        }
    }

    m_backend = ws::input::Backend::Portal;
    m_inputBackendName = m_portal->backendName();
    if (!m_eisCalibrated) {
        // HUD（render_view 的 "input:" 行）直接显示这个字符串：用户看得见"可能偏移"。
        m_inputBackendName += QStringLiteral(" ⚠坐标可能偏移(标定失败)");
    }
    if (RenderGLWidget* widget = gl()) {
        widget->setInputBackendName(m_inputBackendName);
        widget->setCursor(Qt::BlankCursor); // 真实指针在游戏窗内，光标由我们自己画
        widget->setVirtualCursor(QPointF(0, 0), true);
    }
    if (m_shape) {
        m_shape->setInputRegion(m_overlayId, QRect()); // 立即输入穿透
    }
    if (m_inputTimer) {
        m_inputTimer->start();
    }
    std::fprintf(stderr, "[input] 后端=%s 能力=[%s] 缩放=%.4f 会话=%s\n",
                 m_inputBackendName.toUtf8().constData(),
                 m_portal->capabilities().join(QStringLiteral(", ")).toUtf8().constData(),
                 m_eisScale, m_portal->sessionHandle().toUtf8().constData());
    std::fflush(stderr);
    emit inputBackendChanged(m_inputBackendName);
}

void HostSession::onPortalFailed(const QString& reason)
{
    m_portalPending = false;
    const ws::input::Resolution resolution =
        ws::input::resolveBackend(m_inputPreference, false, reason);
    std::fprintf(stderr, "%s\n", resolution.log.toUtf8().constData());
    std::fflush(stderr);

    m_backend = ws::input::Backend::Synthetic;
    m_inputBackendName = ws::input::backendName(m_backend);
    if (m_inputTimer) {
        m_inputTimer->stop();
    }
    if (m_shape) {
        m_shape->restore(m_overlayId); // 回退后 overlay 必须重新收得到鼠标事件
    }
    if (RenderGLWidget* widget = gl()) {
        widget->setVirtualCursor(QPointF(0, 0), false);
        widget->unsetCursor();
        widget->setInputBackendName(m_inputBackendName);
    }
    emit inputBackendChanged(m_inputBackendName);
}

void HostSession::updateVirtualCursor()
{
    RenderGLWidget* widget = gl();
    if (m_backend != ws::input::Backend::Portal || !m_portal || !m_portal->isActive() || !m_tracker
        || !widget) {
        return;
    }
    m_tracker->flush();

    const QPointF screenPos = m_tracker->position();
    const QRect overlay = overlayScreenRect();
    if (overlay.isEmpty()) {
        return;
    }
    const QPointF localPhysical = screenPos - QPointF(overlay.topLeft());
    const QPoint localLogical(int(std::lround(localPhysical.x() / m_renderDpr)),
                              int(std::lround(localPhysical.y() / m_renderDpr)));

    // 工具栏 AutoHide 判定要用虚拟光标（overlay 收不到 Qt 鼠标事件了）。
    widget->setVirtualPointer(QPointF(localLogical), overlay.contains(screenPos.toPoint()));

    const bool toolbarVisible = widget->toolbarState() != ToolbarState::Off
                                && widget->toolbarVisible();
    if (toolbarVisible) {
        const QRect bar = widget->toolbarGeometry();
        m_tracker->setHotZone(
            QRectF(overlay.x() + bar.x() * m_renderDpr, overlay.y() + bar.y() * m_renderDpr,
                   bar.width() * m_renderDpr, bar.height() * m_renderDpr),
            true);
    } else {
        m_tracker->setHotZone(QRectF(), false);
    }
    const bool toolbarMode = m_tracker->zone() == PointerTracker::Zone::Toolbar;

    // overlay 输入区域：工具栏模式收回工具栏，其余全部穿透给游戏。
    if (m_shape) {
        QRect region;
        if (toolbarMode) {
            const QRect bar = widget->toolbarGeometry();
            region = QRect(int(std::lround(bar.x() * m_renderDpr)),
                           int(std::lround(bar.y() * m_renderDpr)),
                           int(std::lround(bar.width() * m_renderDpr)),
                           int(std::lround(bar.height() * m_renderDpr)));
        }
        m_shape->setInputRegion(m_overlayId, region);
    }

    // 自绘光标（控件内坐标）。
    widget->setVirtualCursor(QPointF(localLogical), true);

    // EIS 目标点。
    QPointF targetPhysical;
    QPoint gameLocalDebug;
    if (toolbarMode) {
        targetPhysical = screenPos;
    } else {
        const QPoint gameLocal = ws::input::gameLocalFromLocal(
            widget->destRect(), widget->sourceSize(), widget->cropMargins(), localLogical);
        gameLocalDebug = gameLocal;
        targetPhysical = ws::input::gameLocalToScreenPhysical(m_gameRect, gameLocal);
    }
    m_portal->moveToPhysical(targetPhysical.x(), targetPhysical.y());
    // --input-trace：每 30 次搬移一行「期望/实测/残差」——用户判断"点得准不准"的唯一依据。
    if (m_inputTrace && m_virtualMoves % 30 == 0) {
        const QPointF measured = m_tracker ? m_tracker->queryPointer() : QPointF(-1, -1);
        const QPointF eisLogical = ws::input::physicalToLogical(targetPhysical, m_eisScale);
        std::fprintf(stderr, "%s\n",
                     ws::input::formatPointerTrace(screenPos, toolbarMode, gameLocalDebug, eisLogical,
                                                   measured, m_eisScale)
                         .toUtf8()
                         .constData());
        std::fflush(stderr);
    }
    if (m_virtualMoves == 0) {
        std::fprintf(stderr,
                     "[input] 首帧搬指针: 虚拟光标屏幕=(%.0f,%.0f) overlay=(%dx%d+%d+%d) "
                     "模式=%s gameLocal=(%d,%d) EIS 物理=(%.0f,%.0f)\n",
                     screenPos.x(), screenPos.y(), overlay.width(), overlay.height(), overlay.x(),
                     overlay.y(), toolbarMode ? "工具栏" : "游戏", gameLocalDebug.x(),
                     gameLocalDebug.y(), targetPhysical.x(), targetPhysical.y());
        std::fflush(stderr);
    }
    ++m_virtualMoves;
}

void HostSession::stopInputLayer()
{
    if (m_virtualMoves > 0) {
        std::fprintf(stderr, "[input] 会话结束：虚拟光标累计搬移 %d 次（后端=%s）\n", m_virtualMoves,
                     m_inputBackendName.toUtf8().constData());
        std::fflush(stderr);
    }
    if (m_inputTimer) {
        m_inputTimer->stop();
    }
    if (m_trackerNotifier) {
        if (auto* notifier = qobject_cast<QSocketNotifier*>(m_trackerNotifier)) {
            notifier->setEnabled(false); // 先摘掉，再关 tracker 的 X 连接
        }
        delete m_trackerNotifier;
        m_trackerNotifier = nullptr;
    }
    if (m_portal) {
        m_portal->stop();
        m_portal.reset();
    }
    if (m_shape) {
        m_shape->restore(m_overlayId);
        m_shape->close();
        m_shape.reset();
    }
    if (m_tracker) {
        m_tracker->close();
        m_tracker.reset();
    }
    if (RenderGLWidget* widget = gl()) {
        widget->setVirtualCursor(QPointF(0, 0), false);
        widget->unsetCursor();
    }
    m_backend = ws::input::Backend::Synthetic;
    m_portalPending = false;
}

