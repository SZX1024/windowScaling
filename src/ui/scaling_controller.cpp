#include "scaling_controller.h"

#include "core/capture/x11_source.h"
#include "core/host/host_app.h"
#include "core/host/host_session.h"
#include "core/host/render_view.h"
#include "core/settings/profile_matcher.h"
#include "capture.h"
#include "injector.h"
#include "ui_strings.h"

#include <QGuiApplication>
#include <QImage>
#include <QRect>
#include <QScreen>
#include <QTimer>

#include <cstdio>

namespace ws::ui {

ScalingController::ScalingController(QObject* parent)
    : QObject(parent)
{
}

ScalingController::~ScalingController()
{
    stop();
}

bool ScalingController::start(const ws::settings::AppSettings& settings, unsigned long windowId,
                              QString* error)
{
    if (m_session) {
        return true;
    }

    X11CaptureEngine probe;
    if (!probe.open(nullptr)) {
        if (error) {
            *error = QStringLiteral("无法打开 X display");
        }
        return false;
    }
    unsigned long target = windowId;
    if (target == 0) {
        target = ws::pickTargetWindow(probe);
    }
    if (target == 0 || !probe.setTargetWindow(target)) {
        probe.close();
        if (error) {
            *error = text("msg.noWindow");
        }
        return false;
    }
    const QRect targetRect = probe.targetRect();
    const QString title = probe.getWindowTitle(target);
    probe.close();

    // 配置档匹配：WM_CLASS + 进程名，两者都命中才算命中。
    const ws::settings::WindowIdentity identity = ws::settings::queryWindowIdentity(target);
    const ws::settings::Profile& profile =
        ws::settings::profileFor(settings, identity.winClass, identity.processName);
    const ws::settings::ScalingMode* mode =
        ws::settings::scalingModeFor(settings, profile.scalingMode);

    QVector<ws::ChainEntry> chain;
    QString modeName = QStringLiteral("默认");
    if (mode) {
        modeName = mode->name;
        for (const ws::settings::EffectEntry& entry : mode->effects) {
            chain.append(ws::ChainEntry{entry.effect, entry.params});
        }
    }
    if (chain.isEmpty() && !settings.chain.isEmpty()) {
        for (const ws::settings::EffectEntry& entry : settings.chain) {
            chain.append(ws::ChainEntry{entry.effect, entry.params});
        }
    }

    QVector<ws::Mode> modes;
    for (const ws::settings::ScalingMode& item : settings.scalingModes) {
        ws::Mode converted;
        converted.name = item.name;
        for (const ws::settings::EffectEntry& entry : item.effects) {
            converted.chain.append(ws::ChainEntry{entry.effect, entry.params});
        }
        modes.append(converted);
    }
    if (modes.isEmpty()) {
        ws::Mode fallback;
        fallback.name = modeName;
        fallback.chain = chain;
        modes.append(fallback);
    }

    HostSession::Setup setup;
    setup.target = target;
    setup.targetRect = targetRect;
    setup.overlayGeometry = QGuiApplication::primaryScreen()->geometry();
    setup.title = title.isEmpty() ? QStringLiteral("windowScaling") : title;
    setup.chain = chain;
    setup.chainName = modeName;
    setup.modes = modes;

    auto session = std::make_unique<HostSession>();
    session->setQuitOnEscape(false);
    connect(session.get(), &HostSession::stopRequested, this, &ScalingController::stop,
            Qt::QueuedConnection);
    connect(session.get(), &HostSession::targetLost, this, &ScalingController::stop,
            Qt::QueuedConnection);
    if (!session->start(setup, error)) {
        return false;
    }
    m_session = std::move(session);
    m_target = target;
    m_renderer = m_session->gl() ? m_session->gl()->rendererName() : QString();
    ws::setEmergencySource(m_session->source());

    // 渲染层设置：输出对齐（GAP-005）、帧率限制（GAP-004）、工具栏三态（GAP-009）。
    RenderGLWidget* widget = m_session->gl();
    if (widget) {
        magpiefx::OutputAlignment alignment = magpiefx::OutputAlignment::Center;
        if (!magpiefx::outputAlignmentFromName(profile.outputAlignment, &alignment)) {
            alignment = magpiefx::OutputAlignment::Center;
        }
        widget->setOutputAlignment(alignment);
        widget->setFrameRateLimit(profile.frameRateLimitEnabled, profile.maxFrameRate);
        widget->setToolbarState(ToolbarState::AutoHide);
        // 工具栏「停止」按钮：只结束本次放大会话，不退出进程。
        connect(widget, &RenderGLWidget::stopRequested, this, &ScalingController::stop,
                Qt::QueuedConnection);
        std::printf("[ui] 渲染层: 对齐=%s 限帧=%s 工具栏=AutoHide\n",
                    magpiefx::outputAlignmentName(alignment).toUtf8().constData(),
                    profile.frameRateLimitEnabled
                        ? QStringLiteral("%1 fps（配置 %2）").arg(qBound(10, profile.maxFrameRate, 1000)).arg(profile.maxFrameRate).toUtf8().constData()
                        : "off");
        std::fflush(stdout);
    }

    auto* frame = new QTimer(this);
    frame->setTimerType(Qt::PreciseTimer);
    frame->setInterval(16);
    connect(frame, &QTimer::timeout, this, &ScalingController::tick);
    frame->start();
    m_frameTimer = frame;

    std::printf("[ui] 放大目标 0x%lx「%s」类=%s 进程=%s 配置档=%s 模式=%s\n", target,
                title.toUtf8().constData(), identity.winClass.toUtf8().constData(),
                identity.processName.toUtf8().constData(), profile.name.toUtf8().constData(),
                modeName.toUtf8().constData());
    std::fflush(stdout);

    emit started();
    return true;
}

void ScalingController::stop()
{
    if (!m_session) {
        return;
    }
    if (m_frameTimer) {
        m_frameTimer->stop();
        m_frameTimer->deleteLater();
        m_frameTimer = nullptr;
    }
    ws::setEmergencySource(nullptr);
    m_session->stop();
    m_session.reset();
    m_target = 0;
    emit stopped();
}

void ScalingController::tick()
{
    if (!m_session) {
        return;
    }
    X11Source* source = m_session->source();
    RenderGLWidget* widget = m_session->gl();
    if (!source || !widget) {
        return;
    }
    const QRect rect = source->targetRect();
    if (rect.isValid() && m_session->injector() && rect != m_session->injector()->gameRect()) {
        m_session->injector()->setTarget(m_target, rect);
    }
    QImage image;
    if (source->pollFrame(&image)) {
        widget->setFrame(image);
    }
    widget->update();
}

} // namespace ws::ui
