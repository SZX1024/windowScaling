#pragma once

#include "cursor_overlay.h"
#include "effect_desc.h"
#include "pipeline.h"
#include "toolbar_state.h"

#include <QElapsedTimer>
#include <QImage>
#include <QMargins>
#include <QOpenGLWidget>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

// X11 的 <X11/X.h> 把 Always 定义成宏（2L），会撞上下面的枚举值；本工程不用该宏，先取消。
#ifdef Always
#undef Always
#endif

QT_BEGIN_NAMESPACE
class QOpenGLBuffer;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
class QTimer;
QT_END_NAMESPACE

class QOpenGLFunctions_4_3_Core;

namespace magpiefx {
class Pipeline;
}

//! 用 magpiefx::Pipeline 渲染的 GL 视图：捕获帧 -> 效果链 -> 九宫格对齐呈现 + HUD + 工具栏。
//! 所有 GL 资源在 paintGL 或析构（makeCurrent 之后）创建与释放。
class RenderGLWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    enum class ScaleMode { Fit, Integer, Stretch };
    using Alignment = magpiefx::OutputAlignment;

    static QString scaleModeName(ScaleMode mode);
    static bool scaleModeFromName(const QString& name, ScaleMode* out);

    explicit RenderGLWidget(QWidget* parent = nullptr);
    ~RenderGLWidget() override;

    //! 新的一帧（QImage::Format_RGB32）；只在捕获源报告有 damage 时调用。
    void setFrame(const QImage& rgb32);
    void setChain(const QVector<magpiefx::EffectOption>& chain, const QString& chainName);
    void setInlineParams(bool on);
    void setModeName(const QString& name);
    void setScaleMode(ScaleMode mode);
    ScaleMode scaleMode() const { return m_scaleMode; }
    void setHudVisible(bool on);
    bool hudVisible() const { return m_hud; }
    //! 捕获侧统计（每秒抓帧数与模式），仅用于 HUD。
    void setCaptureInfo(double fps, const QString& modeName);
    //! 帧率限制（GAP-004）：maxFps 会被夹到 [10, 1000]。
    void setFrameRateLimit(bool enabled, int maxFps);
    bool frameRateLimitEnabled() const { return m_limitEnabled; }
    int maxFrameRate() const { return m_maxFps; }
    //! 最小帧率（0 = 关闭，静止画面完全跳过呈现；>0 时在静止超过 1/minFps 秒后重呈上一帧纹理以稳定 GPU 频率）。
    void setMinFrameRate(int fps);
    int minFrameRate() const { return m_minFps; }
    //! 输出对齐（GAP-005）。
    void setOutputAlignment(Alignment alignment);
    Alignment outputAlignment() const { return m_alignment; }
    //! 工具栏三态（GAP-009）。
    void setToolbarState(ToolbarState state);
    ToolbarState toolbarState() const { return m_toolbarState; }
    bool toolbarVisible() const { return m_toolbarVisible; }

    //! GAP-007：开启后把单点 QTouchEvent 换算成 gameLocal 并通过 touchPhase 发出。
    void setTouchEnabled(bool on) { m_touchEnabled = on; }
    bool touchEnabled() const { return m_touchEnabled; }

    //! GAP-003：捕获裁剪边距。m_src 已经是裁剪后的帧尺寸，这里只用于把归一化坐标
    //! 换回源窗口客户区（gameLocal = 裁剪偏移 + 归一化 x 裁剪后尺寸）。
    void setCropMargins(const QMargins& margins);
    QMargins cropMargins() const { return m_crop; }
    //! 当捕获源包含 WM 标题栏时，源客户区相对捕获帧左上角的偏移。
    void setClientOffset(const QPoint& offset);
    QPoint clientOffset() const { return m_clientOffset; }

    //! 自绘光标设置（Magpie「光标」组）。
    void setCursorConfig(const ws::CursorConfig& config);
    ws::CursorConfig cursorConfig() const;

    //! GAP-002：窗口化呈现（内容区就是窗口客户区；全屏时=整屏）。
    //! 只影响诊断输出与工具栏文案，呈现/映射算法相同（等比 Fit + 居中 + 黑边）。
    void setWindowed(bool windowed);
    bool windowed() const { return m_windowed; }
    //! 画面落点（内容区/黑边以外的部分不参与注入，坐标会被 clamp 到边缘）。
    QRect contentRect() const { return m_dest; }

    //! GAP-008：从最终渲染纹理读回一帧（glGetTexImage，非窗口 grab）；
    //! 纹理不可用时退回 grabFramebuffer()。要求 widget 已 show()。
    QImage takeOutputFrame();
    //! 逐通道读回每个 pass 的输出纹理。
    QVector<magpiefx::PassCapture> takePassFrames();

    //! 每一级的实际尺寸（GAP-001 验证用）："Bilinear 1280x720->2560x1440(Fit)"。
    QString stageSummary() const;

    //! 自检接缝（与 ws::Shortcuts::handleKeyPressForTest 同性质）：不依赖真实触摸屏，
    //! 按 phase 0=按下 1=移动 2=抬起 + 控件内坐标走与 QTouchEvent 完全相同的代码路径。
    void simulateTouchForTest(int phase, const QPoint& local);
    //! 多指手势自检接缝：gesture 0=双指轻触(右键) 1=双指竖滑(arg=dy px) 2=双指捏合(arg=factor) 3=TouchCancel。
    void simulateMultiTouchForTest(int gesture, const QPoint& local, double arg = 0.0);

    QRect destRect() const { return m_dest; }
    QSize sourceSize() const { return m_src; }
    QPoint mapToGame(const QPoint& local) const;

    int renderedFrames() const { return m_frames; }
    double renderFps() const { return m_fps; }
    double frameMs() const { return m_frameMs; }
    int glErrorCode() const { return m_glError; }
    QStringList pipelineErrors() const { return m_pipelineErrors; }
    QString chainName() const { return m_chainName; }
    QString gpuSummary() const;
    QString rendererName() const { return m_renderer; }
    QSize lastOutputSize() const { return m_outputSize; }

    //! 统计局（每秒一行 stdout；DEBT-002/DEBT-005 的证据来源）。
    int chainRuns() const { return m_chainRuns; }
    int presentCount() const { return m_presents; }
    int hudPresents() const { return m_hudPresents; }
    int idlePaints() const { return m_idlePaints; }
    int pipelineBuilds() const { return m_pipeline ? m_pipeline->buildCount() : 0; }
    int pipelineRebuilds() const { return m_pipeline ? m_pipeline->rebuildCount() : 0; }

signals:
    void framePainted();
    void stopRequested();
    //! 工具栏（第四个按钮）或快捷键触发的截图请求（GAP-008）。
    void screenshotRequested();
    //! GAP-007 单点触控：phase 0=按下 1=移动 2=抬起（多指只跟第一根触点）。
    void touchPhase(int phase, const QPoint& gameLocal);
    void pointerMoved(const QPoint& gameLocal, unsigned int state);
    void pointerButton(int button, bool pressed, const QPoint& gameLocal, unsigned int state);
    void pointerWheel(int notches, bool up, const QPoint& gameLocal, unsigned int state);
    //! GAP-002：指针进入/离开画面区域（只在跨越边界时发一次）。
    //! 窗口化模式用它把键盘焦点交还游戏，同时不在窗口获得焦点时自动抢回来。
    void pointerEnteredContent();
    void pointerLeftContent();
    //! 工具栏第五个按钮：全屏 <-> 窗口化。
    void windowedToggleRequested();
    //! 窗口化模式下的双指捏合缩放手势。
    void pinchZoom(double factor);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void leaveEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    //! QWidget 没有 touchEvent 虚函数：触摸走 QEvent::TouchBegin/Update/End。
    bool event(QEvent* event) override;

private:
    //! None 是 X11 的宏，这里用 NoAction 避开。
    enum class ToolbarAction {
        NoAction,
        Stop,
        ToggleScale,
        ToggleHud,
        Screenshot,
        ToggleWindowed
    };

    void buildProgram();
    void applyPendingChain();
    void uploadFrame();
    void present(unsigned int texture);
    void presentQuad(unsigned int texture, const QRect& dest, int surfaceWidth, int surfaceHeight);
    QRect destRectFor(const QSize& surface, Alignment alignment) const;
    void computeDest();
    void paintHud(QPainter& painter);
    void paintToolbar(QPainter& painter);
    void paintCursor(QPainter& painter);
    void updateCursorShape();
    bool shouldDrawCursor() const;
    QRect toolbarRect() const;
    ToolbarAction toolbarActionAt(const QPoint& pos) const;
    void updateToolbarVisibility(qint64 nowNsecs);
    void reportStats(qint64 nowNsecs);
    void advancePresentDeadline(qint64 nowNsecs);
    //! QTouchEvent 与 simulateTouchForTest 共用的落地点：local 是控件内坐标。
    void dispatchTouchPhase(int phase, const QPoint& local);
    void updateFps();
    //! WSCALING_ALIGN_TEST=1：渲染层自检（对齐包围盒 + 每效果缩放类型）。
    void runRenderLayerChecks(unsigned int texture);
    QRect checkAlignment(unsigned int texture, const char* label, Alignment alignment,
                         const QSize& canvas);
    void checkScalingRecipes();
    void checkToolbar();
    void checkFrameLimit();

    QOpenGLFunctions_4_3_Core* m_gl = nullptr;
    std::unique_ptr<magpiefx::Pipeline> m_pipeline;

    QOpenGLShaderProgram* m_program = nullptr;
    QOpenGLVertexArrayObject* m_vao = nullptr;
    QOpenGLBuffer* m_vbo = nullptr;

    unsigned int m_texture = 0;
    int m_textureWidth = 0;
    int m_textureHeight = 0;
    unsigned int m_pbos[2] = {0, 0};
    int m_pboIndex = 0;
    qsizetype m_pboSize = 0;

    QImage m_frame;
    bool m_frameDirty = false;
    QSize m_src;
    QSize m_outputSize;
    QRect m_dest;
    unsigned int m_lastTexture = 0;

    QElapsedTimer m_clock;
    QElapsedTimer m_presentClock;
    qint64 m_nextPresentNs = 0;
    qint64 m_lastHudNs = 0;
    double m_frameMs = 0.0;
    double m_fps = 0.0;
    double m_captureFps = 0.0;
    QString m_captureMode;
    int m_count = 0;
    int m_frames = 0;
    int m_glError = 0;

    bool m_hud = true;
    ScaleMode m_scaleMode = ScaleMode::Fit;
    Alignment m_alignment = Alignment::Center;
    QString m_chainName;
    QString m_modeName;
    QString m_renderer;

    bool m_limitEnabled = false;
    int m_maxFps = 60;
    qint64 m_periodNs = 1000000000LL / 60;
    int m_minFps = 0;
    qint64 m_lastPresentNs = 0;

    bool m_forceRepaint = true;
    int m_chainRuns = 0;
    int m_presents = 0;
    int m_hudPresents = 0;
    int m_idlePaints = 0;
    int m_statChainRuns = 0;
    int m_statPresents = 0;
    int m_statHudPresents = 0;
    int m_statIdlePaints = 0;
    qint64 m_lastStatsNs = 0;

    ToolbarState m_toolbarState = ToolbarState::AutoHide;
    bool m_toolbarVisible = false;
    bool m_touchEnabled = false;
    //! 触控进行中：屏蔽同一时刻 Qt 合成的鼠标事件，避免重复注入。
    bool m_touchInProgress = false;
    int m_touchPrimaryId = -1;
    QPointF m_touchPos;
    qint64 m_touchEndNs = 0;
    bool m_twoFingerActive = false;
    qint64 m_twoFingerStartNs = 0;
    QPointF m_twoFingerStartCenter;
    QPointF m_twoFingerLastCenter;
    double m_twoFingerStartDist = 0.0;
    double m_twoFingerLastDist = 0.0;
    double m_twoFingerScrollAccum = 0.0;
    bool m_twoFingerMoved = false;

    QPoint m_pointerPos = QPoint(-1, -1);
    bool m_pointerInside = false;
    bool m_toolbarPressConsumed = false;
    qint64 m_toolbarHideAtNs = -1;

    QMargins m_crop;
    QPoint m_clientOffset;
    bool m_windowed = false;
    bool m_pointerInContent = false;
    bool m_overlayOnlyRepaint = false;

    std::unique_ptr<ws::CursorOverlay> m_cursorOverlay;
    QTimer* m_cursorHideTimer = nullptr;
    bool m_cursorAutoHidden = false;

    bool m_checksPending = false;
    bool m_checksDone = false;

    QVector<magpiefx::EffectOption> m_pendingChain;
    bool m_inlineParams = false;
    bool m_chainDirty = false;
    bool m_compileNoticeShown = false;
    QStringList m_pipelineErrors;
    QImage m_hudCache;
    QString m_hudCacheKey;
    qreal m_hudCacheDpr = 0.0;
};

//! 容器（保持 P0 的 ScalingView 形态：QWidget + 单个 GL 子控件）。
//! GAP-002：窗口化时由它负责「窗口宽高比 = 源画面宽高比」——
//! setSizeIncrement/baseSize 交给 WM 约束（KWin 会按增量吸附），
//! resizeEvent 里再做一次整数像素级修正（WM 不支持的场合兜底）。
class RenderView : public QWidget {
    Q_OBJECT
public:
    explicit RenderView(QWidget* parent = nullptr);
    RenderGLWidget* gl() const { return m_gl; }
    void setFrame(const QImage& rgb32) { m_gl->setFrame(rgb32); }
    void setOutputAlignment(RenderGLWidget::Alignment alignment)
    {
        m_gl->setOutputAlignment(alignment);
    }
    void setFrameRateLimit(bool enabled, int maxFps) { m_gl->setFrameRateLimit(enabled, maxFps); }
    void setToolbarState(ToolbarState state) { m_gl->setToolbarState(state); }

    //! 窗口化：锁定窗口宽高比 = sourceSize（空 = 解除约束，回到全屏无边框）。
    //! 每次窗口尺寸变化都会打印一行 [window] 实测几何（证据可复核）。
    void setAspectConstraint(const QSize& sourceSize);
    QSize aspectConstraint() const { return m_aspect; }
    //! 只影响诊断输出（窗口化 vs 全屏）。
    void setWindowedMode(bool windowed);
    bool windowedMode() const { return m_windowed; }
    //! 把 sizeIncrement/baseSize/minimumSize 应用到窗口（窗口句柄必须已存在）。
    void applyWindowHints();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    void enforceAspect();
    //! 把宽高比写进 WM_NORMAL_HINTS 的 PAspect（Qt 没暴露该 hint）。
    void applyAspectHint();
    void logGeometry(const char* reason);

    RenderGLWidget* m_gl = nullptr;
    QSize m_aspect;
    QSize m_lastGood;
    bool m_windowed = false;
    bool m_adjusting = false;
    QElapsedTimer m_logClock;
    qint64 m_lastLogNs = 0;
};
