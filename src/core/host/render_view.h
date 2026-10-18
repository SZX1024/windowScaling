#pragma once

#include "effect_desc.h"
#include "pipeline.h"

#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLWidget>
#include <QPoint>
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
QT_END_NAMESPACE

class QOpenGLFunctions_4_3_Core;

namespace magpiefx {
class Pipeline;
}

//! 顶部工具栏三态（GAP-009，对齐 Magpie 语义）。
//! Off 不画；Always 常驻；AutoHide 鼠标靠近屏幕顶部显示、离开 2 秒隐藏。
enum class ToolbarState {
    Off,
    Always,
    AutoHide,
};

//! 用 magpiefx::Pipeline 渲染的 GL 视图：捕获帧 -> 效果链 -> 九宫格对齐呈现 + HUD + 工具栏。
//! 所有 GL 资源在 paintGL 或析构（makeCurrent 之后）创建与释放。
class RenderGLWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    enum class ScaleMode { Fit, Integer };
    using Alignment = magpiefx::OutputAlignment;

    explicit RenderGLWidget(QWidget* parent = nullptr);
    ~RenderGLWidget() override;

    //! 新的一帧（QImage::Format_RGB32）；只在捕获源报告有 damage 时调用。
    void setFrame(const QImage& rgb32);
    void setChain(const QVector<magpiefx::EffectOption>& chain, const QString& chainName);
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
    //! 输出对齐（GAP-005）。
    void setOutputAlignment(Alignment alignment);
    Alignment outputAlignment() const { return m_alignment; }
    //! 工具栏三态（GAP-009）。
    void setToolbarState(ToolbarState state);
    ToolbarState toolbarState() const { return m_toolbarState; }
    bool toolbarVisible() const { return m_toolbarVisible; }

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
    void pointerMoved(const QPoint& gameLocal, unsigned int state);
    void pointerButton(int button, bool pressed, const QPoint& gameLocal, unsigned int state);
    void pointerWheel(int notches, bool up, const QPoint& gameLocal, unsigned int state);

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

private:
    //! None 是 X11 的宏，这里用 NoAction 避开。
    enum class ToolbarAction { NoAction, Stop, ToggleScale, ToggleHud };

    void buildProgram();
    void applyPendingChain();
    void uploadFrame();
    void present(unsigned int texture);
    void presentQuad(unsigned int texture, const QRect& dest, int surfaceWidth, int surfaceHeight);
    QRect destRectFor(const QSize& surface, Alignment alignment) const;
    void computeDest();
    void paintHud(QPainter& painter);
    void paintToolbar(QPainter& painter);
    QRect toolbarRect() const;
    ToolbarAction toolbarActionAt(const QPoint& pos) const;
    void updateToolbarVisibility(qint64 nowNsecs);
    void reportStats(qint64 nowNsecs);
    void advancePresentDeadline(qint64 nowNsecs);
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
    QPoint m_pointerPos = QPoint(-1, -1);
    bool m_pointerInside = false;
    bool m_toolbarPressConsumed = false;
    qint64 m_toolbarHideAtNs = -1;

    bool m_checksPending = false;
    bool m_checksDone = false;

    QVector<magpiefx::EffectOption> m_pendingChain;
    bool m_chainDirty = false;
    QStringList m_pipelineErrors;
};

//! 容器（保持 P0 的 ScalingView 形态：QWidget + 单个 GL 子控件）。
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

private:
    RenderGLWidget* m_gl = nullptr;
};
