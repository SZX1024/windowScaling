#include "render_view.h"

#include "pipeline.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions_4_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVersionFunctionsFactory>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cstdio>

#include <X11/Xlib.h>

namespace {

const char* kVertexShader = R"(#version 430 core
layout(location = 0) in vec2 aPos;
uniform vec2 uScale;
uniform vec2 uOffset;
out vec2 vTex;
void main() {
    vTex = vec2(aPos.x * 0.5 + 0.5, 0.5 - aPos.y * 0.5);
    gl_Position = vec4(aPos * uScale + uOffset, 0.0, 1.0);
}
)";

const char* kFragmentShader = R"(#version 430 core
in vec2 vTex;
uniform sampler2D uTex;
out vec4 fragColor;
void main() { fragColor = texture(uTex, vTex); }
)";

int xButtonOf(Qt::MouseButton button)
{
    return button == Qt::LeftButton ? 1 : button == Qt::RightButton ? 2
                                                                  : button == Qt::MiddleButton ? 3 : 0;
}

unsigned int xStateOf(Qt::MouseButtons buttons)
{
    unsigned int state = 0;
    state |= (buttons & Qt::LeftButton) ? Button1Mask : 0;
    state |= (buttons & Qt::RightButton) ? Button2Mask : 0;
    state |= (buttons & Qt::MiddleButton) ? Button3Mask : 0;
    return state;
}

} // namespace

RenderGLWidget::RenderGLWidget(QWidget* parent)
    : QOpenGLWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    m_clock.start();
}

RenderGLWidget::~RenderGLWidget()
{
    makeCurrent();
    if (m_pipeline) {
        m_pipeline->release();
        m_pipeline.reset();
    }
    if (m_texture != 0 && m_gl) {
        m_gl->glDeleteTextures(1, &m_texture);
        m_texture = 0;
    }
    delete m_vbo;
    m_vbo = nullptr;
    delete m_vao;
    m_vao = nullptr;
    delete m_program;
    m_program = nullptr;
    doneCurrent();
}

void RenderGLWidget::initializeGL()
{
    m_gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(context());
    if (!m_gl || !m_gl->initializeOpenGLFunctions()) {
        std::fprintf(stderr, "ws: 无法获取 OpenGL 4.3 Core 函数表\n");
        m_glError = -1;
        return;
    }
    m_renderer = QString::fromLatin1(
        reinterpret_cast<const char*>(m_gl->glGetString(GL_RENDERER)));
    m_gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    m_gl->glDisable(GL_DEPTH_TEST);
    m_gl->glDisable(GL_SCISSOR_TEST);

    m_pipeline = std::make_unique<magpiefx::Pipeline>();
    m_pipeline->setCatalog(magpiefx::scanDefaultDirectories());
    m_pipeline->setFullscreen(true);
    buildProgram();
}

void RenderGLWidget::buildProgram()
{
    static const float quad[] = {-1.f, -1.f, 1.f, -1.f, 1.f, 1.f,
                                 -1.f, -1.f, 1.f, 1.f,  -1.f, 1.f};
    m_program = new QOpenGLShaderProgram(this);
    if (!m_program->addShaderFromSourceCode(QOpenGLShader::Vertex, kVertexShader)
        || !m_program->addShaderFromSourceCode(QOpenGLShader::Fragment, kFragmentShader)
        || !m_program->link()) {
        std::fprintf(stderr, "ws: 呈现着色器编译失败: %s\n",
                     m_program->log().toUtf8().constData());
        m_glError = -2;
        delete m_program;
        m_program = nullptr;
        return;
    }

    m_program->bind();
    m_vao = new QOpenGLVertexArrayObject(this);
    m_vao->create();
    m_vao->bind();
    m_vbo = new QOpenGLBuffer(QOpenGLBuffer::VertexBuffer);
    m_vbo->create();
    m_vbo->bind();
    m_vbo->allocate(quad, static_cast<int>(sizeof(quad)));
    m_program->enableAttributeArray(0);
    m_program->setAttributeBuffer(0, GL_FLOAT, 0, 2, 0);
    m_vbo->release();
    m_vao->release();
    m_program->release();
}

void RenderGLWidget::resizeGL(int w, int h)
{
    if (m_gl) {
        m_gl->glViewport(0, 0, w, h);
    }
    computeDest();
}

void RenderGLWidget::setFrame(const QImage& rgb32)
{
    if (rgb32.isNull()) {
        return;
    }
    m_frame = rgb32;
    m_frameDirty = true;
    m_src = rgb32.size();
    update();
}

void RenderGLWidget::setChain(const QVector<magpiefx::EffectOption>& chain,
                              const QString& chainName)
{
    m_pendingChain = chain;
    m_chainName = chainName;
    m_chainDirty = true;
    m_pipelineErrors.clear();
    computeDest();
    update();
}

void RenderGLWidget::setModeName(const QString& name)
{
    m_modeName = name;
    update();
}

void RenderGLWidget::setScaleMode(ScaleMode mode)
{
    m_scaleMode = mode;
    computeDest();
    update();
}

void RenderGLWidget::setHudVisible(bool on)
{
    m_hud = on;
    update();
}

void RenderGLWidget::setCaptureInfo(double fps, const QString& modeName)
{
    m_captureFps = fps;
    m_captureMode = modeName;
}

void RenderGLWidget::applyPendingChain()
{
    if (!m_chainDirty) {
        return;
    }
    m_chainDirty = false;
    m_outputSize = QSize();
    if (!m_pipeline) {
        return;
    }
    m_pipeline->setChain(m_pendingChain);
    m_pipelineErrors = m_pipeline->errors();
}

void RenderGLWidget::uploadFrame()
{
    if (!m_gl || !m_frameDirty || m_frame.isNull()) {
        return;
    }
    m_frameDirty = false;
    const QImage& image = m_frame;

    if (m_texture == 0 || m_textureWidth != image.width() || m_textureHeight != image.height()) {
        if (m_texture != 0) {
            m_gl->glDeleteTextures(1, &m_texture);
        }
        m_gl->glGenTextures(1, &m_texture);
        m_gl->glBindTexture(GL_TEXTURE_2D, m_texture);
        m_gl->glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, image.width(), image.height());
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        m_textureWidth = image.width();
        m_textureHeight = image.height();
    } else {
        m_gl->glBindTexture(GL_TEXTURE_2D, m_texture);
    }

    m_gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, image.bytesPerLine() / 4);
    // QImage::Format_RGB32 在小端机上按 B,G,R,0xFF 排列，直接以 GL_BGRA 上传。
    m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, image.width(), image.height(), GL_BGRA,
                          GL_UNSIGNED_BYTE, image.constBits());
    m_gl->glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
}

void RenderGLWidget::computeDest()
{
    if (m_src.isEmpty() || width() <= 0 || height() <= 0) {
        m_dest = QRect();
        return;
    }
    const int wid = width();
    const int hei = height();

    if (m_scaleMode == ScaleMode::Integer) {
        int factor = qMin(wid / m_src.width(), hei / m_src.height());
        if (factor >= 1) {
            const int dw = m_src.width() * factor;
            const int dh = m_src.height() * factor;
            m_dest = QRect((wid - dw) / 2, (hei - dh) / 2, dw, dh);
            return;
        }
    }

    const double k = qMin(double(wid) / m_src.width(), double(hei) / m_src.height());
    const int dw = qMax(1, int(m_src.width() * k));
    const int dh = qMax(1, int(m_src.height() * k));
    m_dest = QRect((wid - dw) / 2, (hei - dh) / 2, dw, dh);
}

QPoint RenderGLWidget::mapToGame(const QPoint& local) const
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

void RenderGLWidget::present(unsigned int texture)
{
    if (!m_program || m_dest.isEmpty() || !m_gl) {
        return;
    }
    const float sx = float(double(m_dest.width()) / width());
    const float sy = float(double(m_dest.height()) / height());
    const float ox = float((double(m_dest.x()) + m_dest.width() * 0.5) / width() * 2.0 - 1.0);
    const float oy = float(1.0 - (double(m_dest.y()) + m_dest.height() * 0.5) / height() * 2.0);

    m_program->bind();
    m_program->setUniformValue("uScale", sx, sy);
    m_program->setUniformValue("uOffset", ox, oy);
    m_program->setUniformValue("uTex", 0);
    m_gl->glActiveTexture(GL_TEXTURE0);
    m_gl->glBindTexture(GL_TEXTURE_2D, texture);
    m_vao->bind();
    m_gl->glDrawArrays(GL_TRIANGLES, 0, 6);
    m_vao->release();
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
    m_program->release();
}

void RenderGLWidget::updateFps()
{
    ++m_count;
    ++m_frames;
    const qint64 elapsed = m_clock.elapsed();
    if (elapsed >= 500) {
        m_fps = m_count * 1000.0 / double(elapsed);
        m_count = 0;
        m_clock.restart();
    }
}

void RenderGLWidget::paintHud(QPainter& painter)
{
    QFont font(QStringLiteral("Sans Serif"));
    font.setPixelSize(14);
    painter.setFont(font);
    const QFontMetrics metrics(font);
    const int lineHeight = metrics.height();

    QStringList lines;
    const QString mode = m_scaleMode == ScaleMode::Integer ? QStringLiteral("Integer")
                                                           : QStringLiteral("Fit");
    lines << QStringLiteral("%1x%2 -> %3x%4  %5")
                 .arg(m_src.width())
                 .arg(m_src.height())
                 .arg(m_dest.width())
                 .arg(m_dest.height())
                 .arg(mode);
    lines << QStringLiteral("render %1 fps   frame %2 ms   capture %3 fps (%4)")
                 .arg(m_fps, 0, 'f', 1)
                 .arg(m_frameMs, 0, 'f', 2)
                 .arg(m_captureFps, 0, 'f', 1)
                 .arg(m_captureMode.isEmpty() ? QStringLiteral("-") : m_captureMode);
    lines << QStringLiteral("chain: %1   mode: %2")
                 .arg(m_chainName.isEmpty() ? QStringLiteral("(空)") : m_chainName,
                      m_modeName.isEmpty() ? QStringLiteral("-") : m_modeName);

    QStringList passLines;
    if (m_pipeline) {
        const QVector<magpiefx::EffectPassTiming> timings = m_pipeline->lastTimings();
        QString current;
        for (const magpiefx::EffectPassTiming& timing : timings) {
            const QString item = QStringLiteral("%1#%2 %3ms")
                                     .arg(timing.effect)
                                     .arg(timing.pass)
                                     .arg(timing.ms, 0, 'f', 2);
            if (current.isEmpty()) {
                current = item;
            } else if (current.size() + item.size() + 3 < 72) {
                current += QStringLiteral(" | ") + item;
            } else {
                passLines << current;
                current = item;
            }
        }
        if (!current.isEmpty()) {
            passLines << current;
        }
        if (passLines.isEmpty()) {
            passLines << QStringLiteral("pass timings: (尚未采集)");
        }
        if (m_pipeline->synchronousTiming()) {
            passLines << QStringLiteral("timing: 软件渲染器逐通道 glFinish 实测");
        }
    }
    lines += passLines;

    for (const QString& error : m_pipelineErrors) {
        lines << QStringLiteral("GL/链错误: %1").arg(error.simplified().left(200));
    }
    if (!m_renderer.isEmpty()) {
        lines << QStringLiteral("gl: %1").arg(m_renderer);
    }

    int maxWidth = 0;
    for (const QString& line : lines) {
        maxWidth = qMax(maxWidth, metrics.horizontalAdvance(line));
    }

    const QRect panel(12, 12, maxWidth + 24, lineHeight * lines.size() + 16);
    painter.fillRect(panel, QColor(0, 0, 0, 160));
    int y = panel.top() + 4 + metrics.ascent();
    for (int i = 0; i < lines.size(); ++i) {
        painter.setPen(i == 0 ? QColor(120, 255, 160) : QColor(230, 230, 230));
        painter.drawText(panel.left() + 12, y, lines.at(i));
        y += lineHeight;
    }

    painter.setPen(QColor(200, 200, 200));
    painter.drawText(QRect(width() - 330, height() - lineHeight - 16, 320, lineHeight + 8),
                     Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("Esc 退出   F1 HUD   F2 模式   F3 等比/整数"));
}

void RenderGLWidget::paintGL()
{
    if (!m_gl) {
        return;
    }
    QElapsedTimer frameClock;
    frameClock.start();

    m_gl->glClear(GL_COLOR_BUFFER_BIT);
    applyPendingChain();
    uploadFrame();
    computeDest();

    if (m_pipeline && m_texture != 0 && !m_dest.isEmpty() && !m_src.isEmpty()) {
        m_pipeline->setRendererSize(m_dest.size());
        m_pipeline->setFullscreen(true);
        if (m_pipeline->render(m_gl, m_texture, m_src)) {
            m_outputSize = m_pipeline->outputSize();
            m_gl->glMemoryBarrier(GL_ALL_BARRIER_BITS);
            present(m_pipeline->outputTexture());
            if (!m_pipelineErrors.isEmpty()) {
                m_pipelineErrors.clear();
            }
        } else {
            m_pipelineErrors = m_pipeline->errors();
            if (m_pipelineErrors.isEmpty()) {
                m_pipelineErrors << QStringLiteral("Pipeline::render 失败（无错误文本）");
            }
        }
    }

    const GLenum error = m_gl->glGetError();
    if (error != GL_NO_ERROR) {
        m_glError = int(error);
    }

    m_frameMs = m_frameMs <= 0.0
                    ? double(frameClock.nsecsElapsed()) / 1.0e6
                    : m_frameMs * 0.85 + double(frameClock.nsecsElapsed()) / 1.0e6 * 0.15;

    updateFps();

    if (m_hud) {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        paintHud(painter);
        painter.end();
    }

    emit framePainted();
}

QString RenderGLWidget::gpuSummary() const
{
    if (!m_pipeline) {
        return QString();
    }
    QStringList parts;
    for (const magpiefx::EffectPassTiming& timing : m_pipeline->lastTimings()) {
        parts << QStringLiteral("%1#%2 %3ms")
                     .arg(timing.effect)
                     .arg(timing.pass)
                     .arg(timing.ms, 0, 'f', 3);
    }
    return parts.join(QStringLiteral(" | "));
}

void RenderGLWidget::mouseMoveEvent(QMouseEvent* event)
{
    emit pointerMoved(mapToGame(event->position().toPoint()), xStateOf(event->buttons()));
}

void RenderGLWidget::mousePressEvent(QMouseEvent* event)
{
    const int button = xButtonOf(event->button());
    if (button != 0) {
        grabMouse();
        emit pointerButton(button, true, mapToGame(event->position().toPoint()),
                           xStateOf(event->buttons()));
    }
}

void RenderGLWidget::mouseReleaseEvent(QMouseEvent* event)
{
    const int button = xButtonOf(event->button());
    if (button != 0) {
        emit pointerButton(button, false, mapToGame(event->position().toPoint()),
                           xStateOf(event->buttons()));
        releaseMouse();
    }
}

void RenderGLWidget::wheelEvent(QWheelEvent* event)
{
    const int notches = int(event->angleDelta().y() / 120);
    if (notches != 0) {
        emit pointerWheel(qAbs(notches), notches > 0, mapToGame(event->position().toPoint()),
                          xStateOf(event->buttons()));
    }
}

RenderView::RenderView(QWidget* parent)
    : QWidget(parent)
{
    m_gl = new RenderGLWidget(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_gl);
}
