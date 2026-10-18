#include "host_session.h"

#include "hotkeys.h"
#include "injector.h"
#include "render_view.h"
#include "x11_source.h"

#include <QCoreApplication>
#include <QSocketNotifier>
#include <QTimer>
#include <QWidget>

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

    m_running = true;
    return true;
}

void HostSession::applyChain(const QVector<ws::ChainEntry>& chain, const QString& modeName)
{
    m_chain = chain;
    m_modeName = modeName;
    m_chainName = ws::chainToString(chain);
    RenderGLWidget* widget = gl();
    if (widget) {
        widget->setChain(ws::toEffectOptions(chain), m_chainName);
        widget->setModeName(m_modeName);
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
        m_injector->releaseBelow();
        m_injector->close();
        m_injector.reset();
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
}