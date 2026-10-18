#pragma once

#include "effect_desc.h"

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

QT_BEGIN_NAMESPACE
class QOpenGLBuffer;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;
QT_END_NAMESPACE

class QOpenGLFunctions_4_3_Core;

namespace magpiefx {
class Pipeline;
}

//! 用 magpiefx::Pipeline 渲染的 GL 视图：捕获帧 -> 效果链 -> 等比/整数 Fit 呈现 + HUD。
//! 所有 GL 资源在 paintGL 或析构（makeCurrent 之后）创建与释放。
class RenderGLWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    enum class ScaleMode { Fit, Integer };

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

signals:
    void framePainted();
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
    void wheelEvent(QWheelEvent* event) override;

private:
    void buildProgram();
    void applyPendingChain();
    void uploadFrame();
    void present(unsigned int texture);
    void computeDest();
    void paintHud(QPainter& painter);
    void updateFps();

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

    QElapsedTimer m_clock;
    double m_frameMs = 0.0;
    double m_fps = 0.0;
    double m_captureFps = 0.0;
    QString m_captureMode;
    int m_count = 0;
    int m_frames = 0;
    int m_glError = 0;

    bool m_hud = true;
    ScaleMode m_scaleMode = ScaleMode::Fit;
    QString m_chainName;
    QString m_modeName;
    QString m_renderer;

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

private:
    RenderGLWidget* m_gl = nullptr;
};
