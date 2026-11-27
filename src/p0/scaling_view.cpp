#include "scaling_view.h"

#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLShaderProgram>
#include <QOpenGLTexture>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <X11/Xlib.h>

static const char *kVert = R"(#version 330 core
layout(location = 0) in vec2 aPos;
uniform vec2 uScale;
uniform vec2 uOffset;
out vec2 vTex;
void main() {
    vTex = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5);
    gl_Position = vec4(aPos * uScale + uOffset, 0.0, 1.0);
}
)";

static const char *kFrag = R"(#version 330 core
in vec2 vTex;
uniform sampler2D uTex;
out vec4 fragColor;
void main() { fragColor = texture(uTex, vTex); }
)";

static int xButtonOf(Qt::MouseButton b)
{
    return b == Qt::LeftButton ? 1 : b == Qt::RightButton ? 2 : b == Qt::MiddleButton ? 3 : 0;
}

static unsigned int xStateOf(Qt::MouseButtons b)
{
    unsigned int s = 0;
    s |= (b & Qt::LeftButton) ? Button1Mask : 0;
    s |= (b & Qt::RightButton) ? Button2Mask : 0;
    s |= (b & Qt::MiddleButton) ? Button3Mask : 0;
    return s;
}

ScalingGLWidget::ScalingGLWidget(QWidget *parent)
    : QOpenGLWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    m_clock.start();
}

ScalingGLWidget::~ScalingGLWidget()
{
    makeCurrent();
    delete m_tex;
    delete m_vbo;
    delete m_vao;
    delete m_prog;
    doneCurrent();
}

void ScalingGLWidget::setFrame(const QImage &rgba, qint64 frameUs)
{
    m_frame = rgba;
    m_src = rgba.size();
    m_lastUs = frameUs;
    update();
}

void ScalingGLWidget::setHudVisible(bool on)
{
    m_hud = on;
    update();
}

void ScalingGLWidget::initializeGL()
{
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    m_prog = new QOpenGLShaderProgram(this);
    m_prog->addShaderFromSourceCode(QOpenGLShader::Vertex, kVert);
    m_prog->addShaderFromSourceCode(QOpenGLShader::Fragment, kFrag);
    m_prog->link();
    static const float quad[] = {-1.f, -1.f, 1.f, -1.f, 1.f, 1.f, -1.f, -1.f, 1.f, 1.f, -1.f, 1.f};
    m_prog->bind();
    m_vao = new QOpenGLVertexArrayObject(this);
    m_vao->create();
    m_vao->bind();
    m_vbo = new QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
    m_vbo->create();
    m_vbo->bind();
    m_vbo->allocate(quad, sizeof(quad));
    m_prog->enableAttributeArray(0);
    m_prog->setAttributeBuffer(0, GL_FLOAT, 0, 2, 0);
    m_vbo->release();
    m_vao->release();
    m_prog->release();
}

void ScalingGLWidget::resizeGL(int w, int h)
{
    glViewport(0, 0, w, h);
    recomputeDest();
}

void ScalingGLWidget::recomputeDest()
{
    if (m_src.isEmpty() || width() <= 0 || height() <= 0) {
        m_dest = QRect();
        return;
    }
    const double k = qMin(double(width()) / m_src.width(), double(height()) / m_src.height());
    const int dw = int(m_src.width() * k);
    const int dh = int(m_src.height() * k);
    m_dest = QRect((width() - dw) / 2, (height() - dh) / 2, dw, dh);
}

QPoint ScalingGLWidget::mapToGame(const QPoint &local) const
{
    if (m_dest.isEmpty() || m_src.isEmpty()) {
        return QPoint(0, 0);
    }
    const double u = qBound(0.0, double(local.x() - m_dest.x()) / m_dest.width(), 1.0);
    const double v = qBound(0.0, double(local.y() - m_dest.y()) / m_dest.height(), 1.0);
    const int gx = qBound(0, int(u * (m_src.width() - 1) + 0.5), m_src.width() - 1);
    const int gy = qBound(0, int(v * (m_src.height() - 1) + 0.5), m_src.height() - 1);
    return QPoint(gx, gy);
}

void ScalingGLWidget::drawQuad()
{
    if (m_frame.isNull()) {
        return;
    }
    if (!m_tex || m_tex->width() != m_frame.width() || m_tex->height() != m_frame.height()) {
        delete m_tex;
        m_tex = new QOpenGLTexture(m_frame, QOpenGLTexture::DontGenerateMipMaps);
        m_tex->setMinificationFilter(QOpenGLTexture::Linear);
        m_tex->setMagnificationFilter(QOpenGLTexture::Linear);
    } else {
        m_tex->setData(m_frame);
    }
    const QRect d = m_dest;
    const float sx = float(double(d.width()) / width());
    const float sy = float(double(d.height()) / height());
    const float ox = float((double(d.x()) + d.width() * 0.5) / width() * 2.0 - 1.0);
    const float oy = float(1.0 - (double(d.y()) + d.height() * 0.5) / height() * 2.0);
    m_prog->bind();
    m_prog->setUniformValue("uScale", sx, sy);
    m_prog->setUniformValue("uOffset", ox, oy);
    m_prog->setUniformValue("uTex", 0);
    m_tex->bind(0);
    m_vao->bind();
    glDrawArrays(GL_TRIANGLES, 0, 6);
    m_vao->release();
    m_tex->release(0);
    m_prog->release();
}

void ScalingGLWidget::paintHud(QPainter &p)
{
    QFont f(QStringLiteral("Sans Serif"));
    f.setPixelSize(15);
    p.setFont(f);
    const int lh = QFontMetrics(f).height();
    p.fillRect(QRect(12, 12, 320, lh * 2 + 18), QColor(0, 0, 0, 150));
    p.setPen(QColor(120, 255, 160));
    p.drawText(22, 14 + lh, QStringLiteral("%1x%2 -> %3x%4")
                                 .arg(m_src.width()).arg(m_src.height())
                                 .arg(m_dest.width()).arg(m_dest.height()));
    p.setPen(QColor(230, 230, 230));
    p.drawText(22, 16 + lh * 2, QStringLiteral("fps %1  frame %2 ms")
                                    .arg(m_fps, 0, 'f', 1).arg(m_ms, 0, 'f', 2));
    p.drawText(QRect(width() - 210, height() - lh - 22, 200, lh + 10),
               Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("Esc 退出   F1 HUD"));
}

void ScalingGLWidget::paintGL()
{
    glClear(GL_COLOR_BUFFER_BIT);
    recomputeDest();
    if (m_prog && m_prog->isLinked()) {
        drawQuad();
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (m_hud) {
        paintHud(p);
    }
    p.end();

    if (m_lastUs > 0) {
        m_ms = m_ms <= 0.0 ? m_lastUs / 1000.0 : m_ms * 0.9 + (m_lastUs / 1000.0) * 0.1;
    }
    ++m_count;
    const qint64 el = m_clock.elapsed();
    if (el >= 500) {
        m_fps = m_count * 1000.0 / el;
        m_count = 0;
        m_clock.restart();
    }
    emit framePainted();
}

void ScalingGLWidget::mouseMoveEvent(QMouseEvent *e)
{
    emit pointerMoved(mapToGame(e->position().toPoint()), xStateOf(e->buttons()));
}

void ScalingGLWidget::mousePressEvent(QMouseEvent *e)
{
    const int b = xButtonOf(e->button());
    if (b) {
        grabMouse();
        emit pointerButton(b, true, mapToGame(e->position().toPoint()), xStateOf(e->buttons()));
    }
}

void ScalingGLWidget::mouseReleaseEvent(QMouseEvent *e)
{
    const int b = xButtonOf(e->button());
    if (b) {
        emit pointerButton(b, false, mapToGame(e->position().toPoint()), xStateOf(e->buttons()));
        releaseMouse();
    }
}

void ScalingGLWidget::wheelEvent(QWheelEvent *e)
{
    const int notches = int(e->angleDelta().y() / 120);
    if (notches != 0) {
        emit pointerWheel(qAbs(notches), notches > 0, mapToGame(e->position().toPoint()),
                          xStateOf(e->buttons()));
    }
}

ScalingView::ScalingView(QWidget *parent)
    : QWidget(parent)
{
    m_gl = new ScalingGLWidget(this);
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->addWidget(m_gl);
}

void ScalingView::setFrame(const QImage &rgba, qint64 frameUs)
{
    m_gl->setFrame(rgba, frameUs);
}
