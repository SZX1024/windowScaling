#include "scaling_controller.h"

#include "core/capture/x11_source.h"
#include "core/host/display_options.h"
#include "core/host/host_app.h"
#include "core/host/host_session.h"
#include "core/host/monitor_helper.h"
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
                              QString* error, const QString& modeOverride, int windowedOverride)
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
        target = ws::pickTargetWindow(probe, settings.allowScaleMaximized);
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
    const QString requestedMode =
        !modeOverride.trimmed().isEmpty() ? modeOverride.trimmed() : profile.scalingMode;
    const ws::settings::ScalingMode* mode =
        ws::settings::scalingModeFor(settings, requestedMode);

    // GAP-001：把界面里的 scalingType/scale 一并带进宿主链（否则只存不用）。
    const auto toChainEntry = [](const ws::settings::EffectEntry& entry) {
        ws::ChainEntry node;
        node.effect = entry.effect;
        node.params = entry.params;
        node.scalingType = entry.scalingType;
        node.scale = entry.scale;
        return node;
    };

    QVector<ws::ChainEntry> chain;
    QString modeName = QStringLiteral("默认");
    if (mode) {
        modeName = mode->name;
        for (const ws::settings::EffectEntry& entry : mode->effects) {
            chain.append(toChainEntry(entry));
        }
    }
    if (chain.isEmpty() && !settings.chain.isEmpty()) {
        for (const ws::settings::EffectEntry& entry : settings.chain) {
            chain.append(toChainEntry(entry));
        }
    }

    QVector<ws::Mode> modes;
    for (const ws::settings::ScalingMode& item : settings.scalingModes) {
        ws::Mode converted;
        converted.name = item.name;
        for (const ws::settings::EffectEntry& entry : item.effects) {
            converted.chain.append(toChainEntry(entry));
        }
        modes.append(converted);
    }
    if (modes.isEmpty()) {
        ws::Mode fallback;
        fallback.name = modeName;
        fallback.chain = chain;
        modes.append(fallback);
    }

    // GAP-005：输出对齐（配置档字符串 -> 枚举，无法识别时居中并提示）。
    magpiefx::OutputAlignment alignment = magpiefx::OutputAlignment::Center;
    if (!magpiefx::outputAlignmentFromName(profile.outputAlignment, &alignment)) {
        alignment = magpiefx::OutputAlignment::Center;
        std::fprintf(stderr, "ws: 配置档「%s」的输出对齐 '%s' 无法识别，已回退 center\n",
                     profile.name.toUtf8().constData(),
                     profile.outputAlignment.toUtf8().constData());
    }

    HostSession::Setup setup;
    setup.target = target;
    setup.targetRect = targetRect;
    setup.overlayGeometry = ws::resolveOverlayGeometryForTarget(targetRect, profile.multiMonitorMode);
    setup.title = title.isEmpty() ? QStringLiteral("windowScaling") : title;
    setup.chain = chain;
    setup.chainName = modeName;
    setup.modes = modes;
    // GAP-004/005/006/007/008/009：全部经 Setup 交给 HostSession，CLI 路径也走同一条。
    setup.shortcuts = settings.shortcuts;
    setup.touchEnabled = settings.touchEnabled;
    setup.screenshotDirectory = settings.screenshotDirectory;
    setup.screenshotTemplate = settings.screenshotTemplate;
    setup.screenshotTitle = title;
    setup.screenshotProcess = identity.processName;
    setup.alignment = alignment;
    setup.frameRateLimitEnabled = profile.frameRateLimitEnabled;
    setup.maxFrameRate = profile.maxFrameRate;
    setup.toolbarState = ToolbarState::AutoHide;
    // GAP-002/003：配置档 autoScale=windowed -> 直接窗口化启动；裁剪边距进捕获层。
    if (windowedOverride >= 0) {
        setup.windowed = windowedOverride > 0;
    } else {
        setup.windowed = profile.autoScale == QLatin1String("windowed");
    }
    setup.windowedScale = ws::windowedScaleFromProfile(profile);
    setup.targetTitle = title;
    setup.cropMargins = ws::cropMarginsFromProfile(profile);
    setup.scaleMode = profile.scaleMode;
    setup.is3DGameMode = profile.is3DGameMode;
    setup.keepScreenOn = settings.keepScreenOn;
    setup.minFrameRate = settings.minFrameRate;
    setup.inlineEffectParams = settings.inlineEffectParams;
    setup.captureTitleBar = profile.captureTitleBar;
    setup.duplicateFrameDetectionMode = profile.duplicateFrameDetectionMode;
    setup.drawCursor = profile.drawCursor;
    setup.cursorScaling = profile.cursorScaling;
    setup.cursorInterpolationMode = profile.cursorInterpolationMode;
    setup.adjustCursorSpeed = profile.adjustCursorSpeed;
    setup.autoHideCursor = profile.autoHideCursor;
    setup.autoHideCursorDelay = profile.autoHideCursorDelay;

    auto session = std::make_unique<HostSession>();
    session->setQuitOnEscape(false);
    connect(session.get(), &HostSession::stopRequested, this, &ScalingController::stop,
            Qt::QueuedConnection);
    connect(session.get(), &HostSession::targetLost, this, &ScalingController::stop,
            Qt::QueuedConnection);
    connect(session.get(), &HostSession::shortcutFailed, this,
            &ScalingController::shortcutFailed);
    connect(session.get(), &HostSession::screenshotSaved, this,
            &ScalingController::screenshotSaved);
    connect(session.get(), &HostSession::screenshotFailed, this,
            &ScalingController::screenshotFailed);
    if (!session->start(setup, error)) {
        return false;
    }
    m_session = std::move(session);
    m_target = target;
    m_modeName = modeName;
    m_renderer = m_session->gl() ? m_session->gl()->rendererName() : QString();
    ws::setEmergencySource(m_session->source());

    // 渲染层设置（对齐/限帧/工具栏）已由 HostSession 按 Setup 应用，这里只汇报配置档来源。
    RenderGLWidget* widget = m_session->gl();
    if (widget) {
        // 工具栏「停止」按钮：只结束本次放大会话，不退出进程。
        connect(widget, &RenderGLWidget::stopRequested, this, &ScalingController::stop,
                Qt::QueuedConnection);
        std::printf("[ui] 配置档「%s」: 呈现=%s 初始倍率=%s 裁剪=%s 对齐=%s 限帧=%s 工具栏=AutoHide 触控=%s\n",
                    profile.name.toUtf8().constData(),
                    setup.windowed ? "窗口化" : "全屏",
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
                    magpiefx::outputAlignmentName(alignment).toUtf8().constData(),
                    profile.frameRateLimitEnabled
                        ? QStringLiteral("%1 fps（配置 %2）").arg(qBound(10, profile.maxFrameRate, 1000)).arg(profile.maxFrameRate).toUtf8().constData()
                        : "off",
                    settings.touchEnabled ? "on" : "off");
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
    m_modeName.clear();
    emit stopped();
}

int ScalingController::applyShortcuts(const ws::settings::Shortcuts& shortcuts)
{
    if (!m_session) {
        return 0;
    }
    std::printf("[ui] 热键设置变更 -> 重新注册\n");
    std::fflush(stdout);
    m_session->applyShortcuts(shortcuts);
    return m_session->shortcutFailures();
}

void ScalingController::setTouchEnabled(bool on)
{
    if (m_session) {
        m_session->setTouchEnabled(on);
    }
}

void ScalingController::takeScreenshot()
{
    if (m_session) {
        m_session->takeScreenshot();
    }
}

QStringList ScalingController::takePassScreenshots(const QString& outputDir)
{
    return m_session ? m_session->takePassScreenshots(outputDir) : QStringList();
}

bool ScalingController::toggleWindowed()
{
    if (!m_session) {
        return false;
    }
    m_session->toggleDisplayMode();
    return true;
}

bool ScalingController::isWindowed() const
{
    return m_session && m_session->windowed();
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
