#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QOpenGLWidget>
#include <QPoint>
#include <QRect>
#include <QSize>

class QOpenGLBuffer;
class QOpenGLShaderProgram;
class QOpenGLTexture;
class QOpenGLVertexArrayObject;

class ScalingGLWidget : public QOpenGLWidget {
    Q_OBJECT
public:
    explicit ScalingGLWidget(QWidget *parent = nullptr);
    ~ScalingGLWidget() override;

    void setFrame(const QImage &rgba, qint64 frameUs);
    void setHudVisible(bool on);
    bool hudVisible() const { return m_hud; }
    QRect destRect() const { return m_dest; }
    QSize sourceSize() const { return m_src; }
    QPoint mapToGame(const QPoint &local) const;

signals:
    void framePainted();
    void pointerMoved(const QPoint &gameLocal, unsigned int state);
    void pointerButton(int button, bool pressed, const QPoint &gameLocal, unsigned int state);
    void pointerWheel(int notches, bool up, const QPoint &gameLocal, unsigned int state);

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;
    void mouseMoveEvent(QMouseEvent *e) override;
    void mousePressEvent(QMouseEvent *e) override;
    void mouseReleaseEvent(QMouseEvent *e) override;
    void wheelEvent(QWheelEvent *e) override;

private:
    void recomputeDest();
    void drawQuad();
    void paintHud(QPainter &p);

    QOpenGLShaderProgram *m_prog = nullptr;
    QOpenGLBuffer *m_vbo = nullptr;
    QOpenGLVertexArrayObject *m_vao = nullptr;
    QOpenGLTexture *m_tex = nullptr;
    QImage m_frame;
    QSize m_src;
    QRect m_dest;
    qint64 m_lastUs = 0;
    double m_fps = 0.0;
    double m_ms = 0.0;
    int m_count = 0;
    QElapsedTimer m_clock;
    bool m_hud = true;
};

class ScalingView : public QWidget {
    Q_OBJECT
public:
    explicit ScalingView(QWidget *parent = nullptr);
    ScalingGLWidget *gl() const { return m_gl; }
    void setFrame(const QImage &rgba, qint64 frameUs);

private:
    ScalingGLWidget *m_gl = nullptr;
};
