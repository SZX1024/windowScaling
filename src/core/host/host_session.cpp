#include "host_session.h"

#include "hotkeys.h"
#include "cursor_overlay.h"
#include "injector.h"
#include "monitor_helper.h"
#include "render_view.h"
#include "screen_inhibitor.h"
#include "screenshot.h"
#include "shortcuts.h"
#include "state_guard.h"
#include "x11_source.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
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
    m_source->setCaptureTitleBar(setup.captureTitleBar && !setup.is3DGameMode);
    if (!m_source->setTarget(setup.target)) {
        if (error) {
            *error = QStringLiteral("捕获目标 0x%1 失败：%2")
                         .arg(setup.target, 0, 16)
                         .arg(m_source->lastError());
        }
        stop();
        return false;
    }
    if (setup.is3DGameMode) {
        m_source->setDuplicateFrameMode(X11Source::DuplicateFrameMode::Never);
    } else {
        m_source->setDuplicateFrameMode(
            X11Source::duplicateFrameModeFromName(setup.duplicateFrameDetectionMode));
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

    // ---- GAP-002：窗口按模式创建（窗口化 = 普通带边框窗口；3D 游戏模式强制全屏）----
    m_fullscreenGeometry = setup.overlayGeometry;
    m_targetTitle = setup.targetTitle.isEmpty() ? setup.title : setup.targetTitle;
    m_windowedScale = setup.windowedScale;
    m_is3DGameMode = setup.is3DGameMode;
    m_view = new RenderView();
    m_view->gl()->setCropMargins(m_cropMargins);
    m_view->gl()->setClientOffset(m_source->clientOffset());
    applyDisplayMode(m_is3DGameMode ? false : setup.windowed);

    m_keysGrabbed = m_injector->grabKeys();
    m_grabError = m_injector->takeError();
    m_injector->focusGame();

    m_modes = setup.modes;
    m_activeMode = 0;
    for (int i = 0; i < m_modes.size(); ++i) {
        if (m_modes.at(i).name == setup.chainName) {
            m_activeMode = i;
            break;
        }
    }
    applyChain(setup.chain, setup.chainName);

    RenderGLWidget* widget = m_view->gl();

    // ---- GAP-005 / GAP-004 / GAP-009 / 呈现模式 / 3D 游戏模式 / 自绘光标 ----
    RenderGLWidget::ScaleMode scaleMode = RenderGLWidget::ScaleMode::Fit;
    RenderGLWidget::scaleModeFromName(setup.scaleMode, &scaleMode);
    widget->setInlineParams(setup.inlineEffectParams);
    widget->setScaleMode(scaleMode);
    widget->setOutputAlignment(setup.alignment);
    widget->setFrameRateLimit(setup.frameRateLimitEnabled, setup.maxFrameRate);
    widget->setMinFrameRate(setup.minFrameRate);
    ws::CursorConfig cursorCfg;
    cursorCfg.enabled = setup.drawCursor;
    cursorCfg.scaling = setup.cursorScaling;
    cursorCfg.interpolationMode = setup.cursorInterpolationMode;
    cursorCfg.adjustSpeed = setup.adjustCursorSpeed;
    cursorCfg.autoHide = setup.autoHideCursor;
    cursorCfg.autoHideDelaySec = setup.autoHideCursorDelay;
    widget->setCursorConfig(cursorCfg);
    const ToolbarState effectiveToolbar =
        m_is3DGameMode ? ToolbarState::Off : setup.toolbarState;
    widget->setToolbarState(effectiveToolbar);
    if (m_is3DGameMode) {
        m_source->setDamageEnabled(false);
    }
    if (setup.keepScreenOn) {
        m_inhibitor = std::make_unique<ws::ScreenInhibitor>();
        m_inhibitor->acquire(QStringLiteral("Scaling %1").arg(m_targetTitle));
    }
    std::printf("[host] 渲染层: 模式=%s 对齐=%s 限帧=%s 工具栏=%s 3D=%s\n",
                RenderGLWidget::scaleModeName(scaleMode).toUtf8().constData(),
                magpiefx::outputAlignmentName(setup.alignment).toUtf8().constData(),
                setup.frameRateLimitEnabled
                    ? QStringLiteral("%1 fps").arg(qBound(10, setup.maxFrameRate, 1000))
                          .toUtf8()
                          .constData()
                    : "off",
                toolbarStateName(effectiveToolbar),
                m_is3DGameMode ? "on" : "off");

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
                         if (!m_injector) {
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
    QObject::connect(widget, &RenderGLWidget::pinchZoom, this, [this](double factor) {
        if (!m_view || !m_windowed || factor <= 0.0) {
            return;
        }
        const QSize src = contentSourceSize();
        if (src.isEmpty()) {
            return;
        }
        QScreen* screen = ws::screenForTarget(
            m_injector && m_injector->gameRect().isValid() ? m_injector->gameRect()
                                                           : m_fullscreenGeometry);
        if (!screen) {
            screen = QGuiApplication::primaryScreen();
        }
        const QRect avail = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
        const int targetW = qBound(240, int(std::lround(m_view->width() * factor)), avail.width());
        int targetH = qMax(180, int(std::lround(double(targetW) * src.height() / src.width())));
        int clampedW = targetW;
        if (targetH > avail.height()) {
            targetH = avail.height();
            clampedW = qMax(240, int(std::lround(double(targetH) * src.width() / src.height())));
        }
        m_view->resize(clampedW, targetH);
    });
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
    QScreen* screen = ws::screenForTarget(
        m_injector && m_injector->gameRect().isValid() ? m_injector->gameRect()
                                                       : m_fullscreenGeometry);
    if (!screen) {
        screen = QGuiApplication::primaryScreen();
    }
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
        if (m_source) {
            widget->setClientOffset(m_source->clientOffset());
        }
    }

    const QString baseTitle =
        m_targetTitle.isEmpty() ? QStringLiteral("windowScaling") : m_targetTitle;
    if (windowed) {
        const QSize content = windowedContentSize();
        m_view->setAspectConstraint(contentSourceSize());
        QScreen* targetScreen = ws::screenForTarget(
            m_injector ? m_injector->gameRect() : m_fullscreenGeometry);
        const QRect avail = targetScreen
                                ? targetScreen->availableGeometry()
                                : (QGuiApplication::primaryScreen()
                                       ? QGuiApplication::primaryScreen()->availableGeometry()
                                       : QRect(0, 0, 1920, 1080));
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
    std::fflush(stdout);
}

void HostSession::toggleDisplayMode()
{
    setWindowed(!m_windowed);
}

void HostSession::setWindowed(bool on)
{
    if (!m_view || on == m_windowed || (on && m_is3DGameMode)) {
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
    if (!widget || m_is3DGameMode) {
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

QStringList HostSession::takePassScreenshots(const QString& outputDir)
{
    QStringList saved;
    RenderGLWidget* widget = gl();
    if (!widget) {
        return saved;
    }
    const QVector<magpiefx::PassCapture> captures = widget->takePassFrames();
    if (captures.isEmpty()) {
        return saved;
    }
    QString dir = outputDir.trimmed();
    if (dir.isEmpty()) {
        const QString baseDir = m_screenshotDirectory.trimmed().isEmpty()
                                    ? ws::Screenshot::defaultDirectory()
                                    : m_screenshotDirectory.trimmed();
        dir = QDir(baseDir).filePath(
            QStringLiteral("passes-%1").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))));
    }
    QDir().mkpath(dir);
    for (int i = 0; i < captures.size(); ++i) {
        const magpiefx::PassCapture& cap = captures.at(i);
        QString fx = cap.effect;
        fx.replace(QLatin1Char('/'), QLatin1Char('_'));
        const QString stem = QStringLiteral("%1_%2_pass%3_%4")
                                 .arg(i + 1, 2, 10, QLatin1Char('0'))
                                 .arg(fx)
                                 .arg(cap.pass)
                                 .arg(cap.textureName);
        const QString pngPath = QDir(dir).filePath(stem + QStringLiteral(".png"));
        const QString ddsPath = QDir(dir).filePath(stem + QStringLiteral(".dds"));
        if (cap.image.save(pngPath, "PNG")) {
            saved << pngPath;
        }
        if (ws::Screenshot::saveDds(cap.image, ddsPath)) {
            saved << ddsPath;
        }
    }
    return saved;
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
    RenderGLWidget::ScaleMode next = RenderGLWidget::ScaleMode::Fit;
    switch (widget->scaleMode()) {
    case RenderGLWidget::ScaleMode::Fit:
        next = RenderGLWidget::ScaleMode::Integer;
        break;
    case RenderGLWidget::ScaleMode::Integer:
        next = RenderGLWidget::ScaleMode::Stretch;
        break;
    case RenderGLWidget::ScaleMode::Stretch:
        next = RenderGLWidget::ScaleMode::Fit;
        break;
    }
    widget->setScaleMode(next);
    emit scaleModeChanged(RenderGLWidget::scaleModeName(next));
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
    if (m_inhibitor) {
        m_inhibitor->release();
        m_inhibitor.reset();
    }

    clearActiveState();
}

void HostSession::requestQuit()
{
    // 不能直接 QCoreApplication::quit()：quit() -> QCoreApplication::exit() 会**同步**发射
    // aboutToQuit，而我们连在上面的 stop() 会关掉 Injector 的 Display。
    // 若调用点正处在 Injector::drain() 的 emit 里，回到 drain 的循环就会对已释放对象/Display
    // 调 XPending（PID 292007 的崩溃栈）。排到下一轮事件循环即可彻底断开这条重入路径。
    QMetaObject::invokeMethod(this, [] { QCoreApplication::quit(); }, Qt::QueuedConnection);
}
