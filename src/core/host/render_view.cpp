#include "render_view.h"

#include "input_mapping.h"
#include "pipeline.h"

#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFile>
#include <QFontMetrics>
#include <QLineF>
#include <QMouseEvent>
#include <QPolygonF>
#include <QTouchEvent>
#include <QOpenGLBuffer>
#include <QOpenGLFunctions_4_3_Core>
#include <QOpenGLShaderProgram>
#include <QOpenGLVersionFunctionsFactory>
#include <QOpenGLVertexArrayObject>
#include <QPainter>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <QWindow>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <numeric>

#include <X11/Xlib.h>
#include <X11/Xutil.h>

// Xlib 的 <X11/X.h> 把 Always 定义成宏，会撞上本文件的 ToolbarState::Always；本文件不用该宏。
#ifdef Always
#undef Always
#endif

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

//! 工具栏布局：条 + 五个按钮（停止 / 等比·整数 / HUD / 截图 / 全屏·窗口）。
constexpr int kToolbarButtons = 5;

struct ToolbarLayout {
    QRect bar;
    QRect buttons[kToolbarButtons];
};

ToolbarLayout toolbarLayoutFor(int viewWidth)
{
    const int padding = 6;
    const int gap = 6;
    const int widths[kToolbarButtons] = {64, 100, 76, 64, 88};
    const int height = 34;
    int total = padding * 2 + gap * (kToolbarButtons - 1);
    for (int w : widths) {
        total += w;
    }
    ToolbarLayout layout;
    const int x = qMax(0, (viewWidth - total) / 2);
    layout.bar = QRect(x, 10, total, height);
    int cursor = layout.bar.left() + padding;
    for (int i = 0; i < kToolbarButtons; ++i) {
        layout.buttons[i] = QRect(cursor, layout.bar.top() + (height - 24) / 2, widths[i], 24);
        cursor += widths[i] + gap;
    }
    return layout;
}

//! WM 宽高比提示专用连接（Qt 没有暴露 PAspect；X11 的 WM_NORMAL_HINTS 是系统原生做法）。
Display* hintDisplay()
{
    static Display* display = XOpenDisplay(nullptr);
    return display;
}

const char kFixedSizeEffect[] = R"(//!MAGPIE EFFECT
//!VERSION 1

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
//!WIDTH INPUT_WIDTH * 3
//!HEIGHT INPUT_HEIGHT * 2
Texture2D OUTPUT;

//!SAMPLER
//!FILTER LINEAR
//!TEXTURE INPUT
SamplerState sam;

//!PASS 1
//!IN INPUT
//!OUT OUTPUT
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 8, 8, 1
void Pass1(uint2 blockStart, uint3 threadId)
{
    uint2 p = blockStart + threadId.xy;
    if (any(greaterThanEqual(p, GetOutputSize()))) return;
    vec2 uv = (vec2(p) + 0.5) / vec2(GetOutputSize());
    imageStore(OUTPUT, ivec2(p), textureLod(INPUT, uv, 0.0));
}
)";

} // namespace

RenderGLWidget::RenderGLWidget(QWidget* parent)
    : QOpenGLWidget(parent)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::NoFocus);
    setAttribute(Qt::WA_OpaquePaintEvent, true);
    // GAP-007：不开这个属性 Qt 根本不会投递 QTouchEvent。
    setAttribute(Qt::WA_AcceptTouchEvents, true);
    m_clock.start();
    m_presentClock.start();
    m_checksPending = qgetenv("WSCALING_ALIGN_TEST") == "1";

    // 诊断用限帧覆盖（与 WSCALING_SYNC_TIMING 同性质）；界面路径随后会用配置档值覆盖它。
    const QByteArray fpsOverride = qgetenv("WSCALING_MAX_FPS");
    if (!fpsOverride.isEmpty()) {
        bool ok = false;
        const int value = fpsOverride.toInt(&ok);
        if (ok) {
            setFrameRateLimit(true, value);
        }
    }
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

    // GAP-002：全屏<->窗口化切换会重建原生窗口（窗口标志/边框变了），Qt 随之重建 GL 上下文
    // 并再次调用 initializeGL。旧对象属于已经销毁的上下文，先按新上下文重来一遍。
    delete m_program;
    m_program = nullptr;
    delete m_vao;
    m_vao = nullptr;
    delete m_vbo;
    m_vbo = nullptr;
    if (m_pipeline) {
        m_pipeline->release();
        m_pipeline.reset();
    }
    m_texture = 0;
    m_textureWidth = 0;
    m_textureHeight = 0;
    m_lastTexture = 0;
    m_outputSize = QSize();
    m_chainDirty = true; // 上下文重建后效果链必须重新下发

    m_pipeline = std::make_unique<magpiefx::Pipeline>();
    m_pipeline->setCatalog(magpiefx::scanDefaultDirectories());
    m_pipeline->setFullscreen(true);
    m_pipeline->setOutputAlignment(m_alignment);
    buildProgram();
    m_presentClock.restart();
    m_lastStatsNs = 0;
    m_forceRepaint = true;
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
    // 窗口尺寸变化必须立即重绘（GAP-005 / DEBT-002）。
    m_forceRepaint = true;
    m_lastTexture = 0;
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
    m_lastTexture = 0;
    m_forceRepaint = true;
    computeDest();
    update();
}

void RenderGLWidget::setModeName(const QString& name)
{
    m_modeName = name;
    m_forceRepaint = true;
    update();
}

void RenderGLWidget::setScaleMode(ScaleMode mode)
{
    m_scaleMode = mode;
    computeDest();
    m_forceRepaint = true;
    update();
}

void RenderGLWidget::setHudVisible(bool on)
{
    m_hud = on;
    m_forceRepaint = true;
    update();
}

void RenderGLWidget::setCropMargins(const QMargins& margins)
{
    if (m_crop == margins) {
        return;
    }
    m_crop = margins;
    m_forceRepaint = true;
    update();
}

void RenderGLWidget::setWindowed(bool windowed)
{
    if (m_windowed == windowed) {
        return;
    }
    m_windowed = windowed;
    m_forceRepaint = true;
    std::printf("[render] 呈现模式=%s（映射基准=窗口客户区内容区）\n",
                windowed ? "窗口化" : "全屏");
    std::fflush(stdout);
    update();
}

void RenderGLWidget::setCaptureInfo(double fps, const QString& modeName)
{
    m_captureFps = fps;
    m_captureMode = modeName;
}

void RenderGLWidget::setFrameRateLimit(bool enabled, int maxFps)
{
    const int clamped = qBound(10, maxFps, 1000);
    const bool changed = enabled != m_limitEnabled || clamped != m_maxFps;
    m_limitEnabled = enabled;
    m_maxFps = clamped;
    m_periodNs = m_limitEnabled ? (1000000000LL / qint64(m_maxFps)) : 0;
    if (changed) {
        m_nextPresentNs = 0;
        m_forceRepaint = true;
        update();
    }
}

void RenderGLWidget::setOutputAlignment(Alignment alignment)
{
    if (alignment == m_alignment) {
        return;
    }
    m_alignment = alignment;
    if (m_pipeline) {
        m_pipeline->setOutputAlignment(alignment);
    }
    computeDest();
    m_forceRepaint = true;
    update();
}

void RenderGLWidget::setToolbarState(ToolbarState state)
{
    if (state == m_toolbarState) {
        return;
    }
    m_toolbarState = state;
    m_toolbarHideAtNs = -1;
    m_forceRepaint = true;
    update();
}

QImage RenderGLWidget::takeOutputFrame()
{
    // GAP-008：直接读最终渲染纹理（glGetTexImage），而不是窗口 grabFrameBuffer ——
    // 后者会带上 HUD/工具栏，且依赖 compositor。纹理不可用时才退回 grabFramebuffer()。
    QImage image;
    if (context() && m_pipeline) {
        makeCurrent();
        const unsigned int texture = m_pipeline->outputTexture();
        const QSize size = m_pipeline->outputSize();
        if (texture != 0 && size.width() > 0 && size.height() > 0) {
            QImage raw(size, QImage::Format_RGBA8888);
            m_gl->glBindTexture(GL_TEXTURE_2D, texture);
            m_gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
            m_gl->glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, raw.bits());
            m_gl->glBindTexture(GL_TEXTURE_2D, 0);
            const GLenum error = m_gl->glGetError();
            if (error == GL_NO_ERROR) {
                // 纹理第 0 行就是画面顶行（呈现着色器用 vTex.y = 0.5 - y*0.5 采样，
                // 与把 QImage 顶行上传成纹理第 0 行配套），所以这里不能再翻转一次。
                image = raw;
            } else {
                m_glError = int(error);
            }
        }
        doneCurrent();
    }
    if (image.isNull()) {
        image = grabFramebuffer();
    }
    return image;
}

QString RenderGLWidget::stageSummary() const
{
    if (!m_pipeline) {
        return QString();
    }
    QStringList parts;
    for (const magpiefx::EffectStage& stage : m_pipeline->stages()) {
        parts << QStringLiteral("%1 %2x%3->%4x%5(%6)")
                     .arg(stage.name)
                     .arg(stage.inputSize.width())
                     .arg(stage.inputSize.height())
                     .arg(stage.outputSize.width())
                     .arg(stage.outputSize.height())
                     .arg(magpiefx::scalingTypeName(stage.scalingType));
    }
    return parts.join(QStringLiteral(" | "));
}

void RenderGLWidget::dispatchTouchPhase(int phase, const QPoint& local)
{
    const QPoint game = mapToGame(local);
    if (phase == 0) {
        m_touchInProgress = true;
    } else if (phase == 2) {
        m_touchInProgress = false;
        m_touchEndNs = m_presentClock.nsecsElapsed();
    }
    emit touchPhase(phase, game);
}

void RenderGLWidget::simulateTouchForTest(int phase, const QPoint& local)
{
    if (!m_touchEnabled) {
        m_touchEnabled = true;
    }
    m_touchPos = QPointF(local);
    dispatchTouchPhase(phase, local);
}

bool RenderGLWidget::event(QEvent* event)
{
    switch (event->type()) {
    case QEvent::TouchBegin:
    case QEvent::TouchUpdate:
    case QEvent::TouchEnd: {
        if (!m_touchEnabled) {
            break;
        }
        auto* touch = static_cast<QTouchEvent*>(event);
        // 只跟第一根手指（多点不支持，见 Injector::touch* 的说明）。
        if (!touch->points().isEmpty()) {
            m_touchPos = touch->points().first().position();
        }
        const int phase = event->type() == QEvent::TouchBegin
                              ? 0
                              : (event->type() == QEvent::TouchEnd ? 2 : 1);
        dispatchTouchPhase(phase, m_touchPos.toPoint());
        event->accept();
        return true;
    }
    default:
        break;
    }
    return QOpenGLWidget::event(event);
}

void RenderGLWidget::applyPendingChain()
{
    if (!m_chainDirty) {
        return;
    }
    m_chainDirty = false;
    m_outputSize = QSize();
    m_lastTexture = 0;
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
        // 输入纹理换了（捕获源尺寸变化）-> 呈现用的缓存纹理失效
        m_lastTexture = 0;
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

QRect RenderGLWidget::destRectFor(const QSize& surface, Alignment alignment) const
{
    const int wid = surface.width();
    const int hei = surface.height();
    if (m_src.isEmpty() || wid <= 0 || hei <= 0) {
        return QRect();
    }

    int dw = 0;
    int dh = 0;
    bool haveDest = false;
    if (m_scaleMode == ScaleMode::Integer) {
        const int factor = qMin(wid / m_src.width(), hei / m_src.height());
        if (factor >= 1) {
            dw = m_src.width() * factor;
            dh = m_src.height() * factor;
            haveDest = true;
        }
    }
    if (!haveDest) {
        const double k = qMin(double(wid) / m_src.width(), double(hei) / m_src.height());
        dw = qMax(1, int(m_src.width() * k));
        dh = qMax(1, int(m_src.height() * k));
    }

    int x = (wid - dw) / 2;
    int y = (hei - dh) / 2;
    switch (alignment) {
    case Alignment::TopLeft:
        x = 0;
        y = 0;
        break;
    case Alignment::TopCenter:
        y = 0;
        break;
    case Alignment::TopRight:
        x = wid - dw;
        y = 0;
        break;
    case Alignment::Left:
        x = 0;
        break;
    case Alignment::Center:
        break;
    case Alignment::Right:
        x = wid - dw;
        break;
    case Alignment::BottomLeft:
        x = 0;
        y = hei - dh;
        break;
    case Alignment::BottomCenter:
        y = hei - dh;
        break;
    case Alignment::BottomRight:
        x = wid - dw;
        y = hei - dh;
        break;
    }
    return QRect(x, y, dw, dh);
}

void RenderGLWidget::computeDest()
{
    m_dest = destRectFor(QSize(width(), height()), m_alignment);
}

QPoint RenderGLWidget::mapToGame(const QPoint& local) const
{
    // 实现在 input_mapping.h（纯函数，可离线单测 --input-selftest）：
    // GAP-003 的裁剪偏移也在这里，gameLocal = 裁剪偏移 + 归一化 x 裁剪后尺寸；
    // 黑边区 clamp 到画面边缘，与全屏模式行为一致。
    return ws::input::gameLocalFromLocal(m_dest, m_src, m_crop, local);
}

void RenderGLWidget::setVirtualCursor(const QPointF& local, bool visible)
{
    const bool moved = !m_cursorVisible || QLineF(m_cursorPos, local).length() > 0.5;
    if (moved || visible != m_cursorVisible) {
        m_cursorPos = local;
        m_cursorVisible = visible;
        m_cursorDirty = true;
        update();
    }
}

void RenderGLWidget::setVirtualPointer(const QPointF& local, bool inside)
{
    m_pointerPos = local.toPoint();
    m_pointerInside = inside;
    const bool before = m_toolbarVisible;
    updateToolbarVisibility(m_presentClock.nsecsElapsed());
    if (before != m_toolbarVisible) {
        m_cursorDirty = true;
        update();
    }
}

void RenderGLWidget::setInputBackendName(const QString& name)
{
    if (m_inputBackend != name) {
        m_inputBackend = name;
        m_forceRepaint = true;
    }
}

void RenderGLWidget::paintCursor(QPainter& painter)
{
    if (!m_cursorVisible) {
        return;
    }
    // 经典箭头（约 12x19 逻辑像素），白填充 + 深色描边：在任何画面上都看得清。
    static const double kArrow[7][2] = {
        {0.0, 0.0},  {0.0, 17.0}, {4.0, 13.0}, {7.0, 19.0},
        {9.5, 18.0}, {6.5, 12.0}, {11.0, 12.0},
    };
    QPolygonF polygon;
    for (const auto& point : kArrow) {
        polygon << QPointF(point[0], point[1]);
    }
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.translate(m_cursorPos);
    painter.setPen(QPen(QColor(18, 18, 22, 235), 1.2));
    painter.setBrush(QColor(250, 250, 250, 235));
    painter.drawPolygon(polygon);
    painter.restore();
}

void RenderGLWidget::presentQuad(unsigned int texture, const QRect& dest, int surfaceWidth,
                                 int surfaceHeight)
{
    if (!m_program || dest.isEmpty() || surfaceWidth <= 0 || surfaceHeight <= 0 || texture == 0) {
        return;
    }
    const float sx = float(double(dest.width()) / surfaceWidth);
    const float sy = float(double(dest.height()) / surfaceHeight);
    const float ox = float((double(dest.x()) + dest.width() * 0.5) / surfaceWidth * 2.0 - 1.0);
    const float oy = float(1.0 - (double(dest.y()) + dest.height() * 0.5) / surfaceHeight * 2.0);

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

void RenderGLWidget::present(unsigned int texture)
{
    presentQuad(texture, m_dest, width(), height());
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

void RenderGLWidget::advancePresentDeadline(qint64 nowNsecs)
{
    if (!m_limitEnabled) {
        return;
    }
    m_nextPresentNs += m_periodNs;
    if (m_nextPresentNs <= nowNsecs) {
        m_nextPresentNs = nowNsecs + m_periodNs;
    }
}

void RenderGLWidget::updateToolbarVisibility(qint64 nowNsecs)
{
    bool visible = false;
    switch (m_toolbarState) {
    case ToolbarState::Off:
        m_toolbarHideAtNs = -1;
        visible = false;
        break;
    case ToolbarState::Always:
        visible = true;
        break;
    case ToolbarState::AutoHide: {
        const bool overBar = m_toolbarVisible && toolbarRect().contains(m_pointerPos);
        const bool nearTop = m_pointerInside && m_pointerPos.y() <= 8;
        if (nearTop) {
            visible = true;
            m_toolbarHideAtNs = -1;
        } else if (overBar) {
            visible = true;
            m_toolbarHideAtNs = nowNsecs + 2000000000LL;
        } else if (m_toolbarVisible) {
            if (m_toolbarHideAtNs < 0) {
                m_toolbarHideAtNs = nowNsecs + 2000000000LL;
            }
            visible = nowNsecs < m_toolbarHideAtNs;
        }
        break;
    }
    }
    if (visible != m_toolbarVisible) {
        m_toolbarVisible = visible;
        m_forceRepaint = true;
    }
}

QRect RenderGLWidget::toolbarRect() const
{
    return toolbarLayoutFor(width()).bar;
}

RenderGLWidget::ToolbarAction RenderGLWidget::toolbarActionAt(const QPoint& pos) const
{
    const ToolbarLayout layout = toolbarLayoutFor(width());
    if (!layout.bar.contains(pos)) {
        return ToolbarAction::NoAction;
    }
    if (layout.buttons[0].contains(pos)) {
        return ToolbarAction::Stop;
    }
    if (layout.buttons[1].contains(pos)) {
        return ToolbarAction::ToggleScale;
    }
    if (layout.buttons[2].contains(pos)) {
        return ToolbarAction::ToggleHud;
    }
    if (layout.buttons[3].contains(pos)) {
        return ToolbarAction::Screenshot;
    }
    if (layout.buttons[4].contains(pos)) {
        return ToolbarAction::ToggleWindowed;
    }
    return ToolbarAction::NoAction;
}

void RenderGLWidget::reportStats(qint64 nowNsecs)
{
    if (m_lastStatsNs == 0) {
        m_lastStatsNs = nowNsecs;
        return;
    }
    if (nowNsecs - m_lastStatsNs < 1000000000LL) {
        return;
    }
    const double secs = double(nowNsecs - m_lastStatsNs) / 1.0e9;
    const int chainRuns = m_chainRuns - m_statChainRuns;
    const int presents = m_presents - m_statPresents;
    const int hud = m_hudPresents - m_statHudPresents;
    const int idle = m_idlePaints - m_statIdlePaints;
    std::printf("[render] %.1fs: chain_runs=%d presents=%d (其中 HUD 刷新=%d) idle_paints=%d | "
                "累计 chain_runs=%d presents=%d builds=%d rebuilds=%d fps=%.1f\n",
                secs, chainRuns, presents, hud, idle, m_chainRuns, m_presents, pipelineBuilds(),
                pipelineRebuilds(), m_fps);
    std::fflush(stdout);
    // GAP-001 证据：每级输入/输出尺寸与生效的缩放类型。
    const QString stages = stageSummary();
    if (!stages.isEmpty()) {
        std::printf("[render] 级尺寸: %s\n", stages.toUtf8().constData());
        std::fflush(stdout);
    }
    m_statChainRuns = m_chainRuns;
    m_statPresents = m_presents;
    m_statHudPresents = m_hudPresents;
    m_statIdlePaints = m_idlePaints;
    m_lastStatsNs = nowNsecs;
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
    lines << QStringLiteral("%1x%2 -> %3x%4  %5  对齐 %6")
                 .arg(m_src.width())
                 .arg(m_src.height())
                 .arg(m_dest.width())
                 .arg(m_dest.height())
                 .arg(mode, magpiefx::outputAlignmentName(m_alignment));
    lines << QStringLiteral("render %1 fps   frame %2 ms   capture %3 fps (%4)   limit %5")
                 .arg(m_fps, 0, 'f', 1)
                 .arg(m_frameMs, 0, 'f', 2)
                 .arg(m_captureFps, 0, 'f', 1)
                 .arg(m_captureMode.isEmpty() ? QStringLiteral("-") : m_captureMode,
                      m_limitEnabled ? QStringLiteral("%1 fps").arg(m_maxFps)
                                     : QStringLiteral("off"));
    lines << QStringLiteral("chain_runs %1   presents %2 (hud %3)   rebuilds %4   builds %5")
                 .arg(m_chainRuns)
                 .arg(m_presents)
                 .arg(m_hudPresents)
                 .arg(pipelineRebuilds())
                 .arg(pipelineBuilds());
    lines << QStringLiteral("chain: %1   mode: %2")
                 .arg(m_chainName.isEmpty() ? QStringLiteral("(空)") : m_chainName,
                      m_modeName.isEmpty() ? QStringLiteral("-") : m_modeName);
    lines << QStringLiteral("input: %1")
                 .arg(m_inputBackend.isEmpty() ? QStringLiteral("(未设置)") : m_inputBackend);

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

    // 让开顶部工具栏（y=10..44）
    const QRect panel(12, 52, maxWidth + 24, lineHeight * lines.size() + 16);
    painter.fillRect(panel, QColor(0, 0, 0, 160));
    int y = panel.top() + 4 + metrics.ascent();
    for (int i = 0; i < lines.size(); ++i) {
        painter.setPen(i == 0 ? QColor(120, 255, 160) : QColor(230, 230, 230));
        painter.drawText(panel.left() + 12, y, lines.at(i));
        y += lineHeight;
    }

    painter.setPen(QColor(200, 200, 200));
    painter.drawText(QRect(width() - 430, height() - lineHeight - 16, 420, lineHeight + 8),
                     Qt::AlignRight | Qt::AlignVCenter,
                     QStringLiteral("Esc 退出   F1 HUD   F2 模式   F3 等比/整数   顶部工具栏: 停止/等比·整数/HUD"));
}

void RenderGLWidget::paintToolbar(QPainter& painter)
{
    const ToolbarLayout layout = toolbarLayoutFor(width());
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(20, 20, 24, 210));
    painter.drawRoundedRect(layout.bar, 8, 8);

    const QString labels[kToolbarButtons] = {
        QStringLiteral("停止"),
        m_scaleMode == ScaleMode::Integer ? QStringLiteral("整数") : QStringLiteral("等比"),
        m_hud ? QStringLiteral("HUD 开") : QStringLiteral("HUD 关"),
        QStringLiteral("截图"),
        m_windowed ? QStringLiteral("窗口化") : QStringLiteral("全屏"),
    };
    QFont font(QStringLiteral("Sans Serif"));
    font.setPixelSize(13);
    painter.setFont(font);
    for (int i = 0; i < kToolbarButtons; ++i) {
        const bool hovered = layout.buttons[i].contains(m_pointerPos);
        painter.setBrush(hovered ? QColor(70, 110, 170, 230) : QColor(48, 48, 56, 230));
        painter.drawRoundedRect(layout.buttons[i], 6, 6);
        painter.setPen(QColor(235, 235, 235));
        painter.drawText(layout.buttons[i], Qt::AlignCenter, labels[i]);
        painter.setPen(Qt::NoPen);
    }
}

void RenderGLWidget::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    m_pointerPos = pos;
    m_pointerInside = true;
    // 触控期间（含抬手后 250ms）Qt 合成的鼠标事件不再注入，避免与 touchPhase 重复。
    if (m_touchInProgress
        || (m_touchEndNs > 0 && m_presentClock.nsecsElapsed() - m_touchEndNs < 250000000LL)) {
        return;
    }
    // 工具栏区域吃掉鼠标事件（不注入给游戏）
    if (m_toolbarVisible && toolbarRect().contains(pos)) {
        m_forceRepaint = true;
        update();
        return;
    }
    // GAP-002：跨越「画面区域」边界时发一次事件，供宿主在窗口化模式下把键盘交还游戏。
    const bool inContent = !m_dest.isEmpty() && m_dest.contains(pos);
    if (inContent != m_pointerInContent) {
        m_pointerInContent = inContent;
        if (inContent) {
            emit pointerEnteredContent();
        } else {
            emit pointerLeftContent();
        }
    }
    emit pointerMoved(mapToGame(pos), xStateOf(event->buttons()));
}

void RenderGLWidget::leaveEvent(QEvent* event)
{
    m_pointerInside = false;
    if (m_pointerInContent) {
        m_pointerInContent = false;
        emit pointerLeftContent();
    }
    QOpenGLWidget::leaveEvent(event);
}

void RenderGLWidget::showEvent(QShowEvent* event)
{
    QOpenGLWidget::showEvent(event);
    // 重新显示时 compositor 可能丢弃了上一帧，必须重绘一次（事件驱动，不是每帧成本）。
    m_forceRepaint = true;
    m_nextPresentNs = 0;
    update();
}

void RenderGLWidget::mousePressEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    m_pointerPos = pos;
    m_pointerInside = true;
    if (m_touchInProgress) {
        return; // 触控已通过 touchPhase 注入
    }
    if (m_toolbarVisible) {
        const ToolbarAction action = toolbarActionAt(pos);
        if (action != ToolbarAction::NoAction) {
            m_toolbarPressConsumed = true;
            switch (action) {
            case ToolbarAction::Stop:
                emit stopRequested();
                break;
            case ToolbarAction::ToggleScale:
                setScaleMode(m_scaleMode == ScaleMode::Fit ? ScaleMode::Integer : ScaleMode::Fit);
                break;
            case ToolbarAction::ToggleHud:
                setHudVisible(!m_hud);
                break;
            case ToolbarAction::Screenshot:
                emit screenshotRequested();
                break;
            case ToolbarAction::ToggleWindowed:
                emit windowedToggleRequested();
                break;
            case ToolbarAction::NoAction:
                break;
            }
            m_forceRepaint = true;
            update();
            return;
        }
        if (toolbarRect().contains(pos)) {
            m_toolbarPressConsumed = true;
            return;
        }
    }

    const int button = xButtonOf(event->button());
    if (button != 0) {
        // 全屏窗靠 X 的隐式抓取即可，不再显式 grabMouse()（BUG-003）。
        emit pointerButton(button, true, mapToGame(pos), xStateOf(event->buttons()));
    }
}

void RenderGLWidget::mouseReleaseEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    m_pointerPos = pos;
    if (m_touchInProgress
        || (m_touchEndNs > 0 && m_presentClock.nsecsElapsed() - m_touchEndNs < 250000000LL)) {
        return;
    }
    if (m_toolbarPressConsumed) {
        m_toolbarPressConsumed = false;
        return;
    }
    const int button = xButtonOf(event->button());
    if (button != 0) {
        emit pointerButton(button, false, mapToGame(pos), xStateOf(event->buttons()));
    }
}

void RenderGLWidget::wheelEvent(QWheelEvent* event)
{
    if (m_toolbarVisible && toolbarRect().contains(event->position().toPoint())) {
        return; // 工具栏吃掉滚轮
    }
    const int notches = int(event->angleDelta().y() / 120);
    if (notches != 0) {
        emit pointerWheel(qAbs(notches), notches > 0, mapToGame(event->position().toPoint()),
                          xStateOf(event->buttons()));
    }
}

QRect RenderGLWidget::checkAlignment(unsigned int texture, const char* label, Alignment alignment,
                                    const QSize& canvas)
{
    QRect box;
    if (!m_gl || texture == 0 || !m_program) {
        return box;
    }
    GLint prevFbo = 0;
    GLint prevViewport[4] = {0, 0, 1, 1};
    m_gl->glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);
    m_gl->glGetIntegerv(GL_VIEWPORT, prevViewport);

    GLuint fbo = 0;
    GLuint color = 0;
    m_gl->glGenTextures(1, &color);
    m_gl->glBindTexture(GL_TEXTURE_2D, color);
    m_gl->glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, canvas.width(), canvas.height());
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    m_gl->glGenFramebuffers(1, &fbo);
    m_gl->glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    m_gl->glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    const GLenum status = m_gl->glCheckFramebufferStatus(GL_FRAMEBUFFER);

    const QRect dest = destRectFor(canvas, alignment);
    int content = 0;
    if (status == GL_FRAMEBUFFER_COMPLETE) {
        m_gl->glViewport(0, 0, canvas.width(), canvas.height());
        m_gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        m_gl->glClear(GL_COLOR_BUFFER_BIT);
        presentQuad(texture, dest, canvas.width(), canvas.height());

        QVector<uchar> pixels(canvas.width() * canvas.height() * 4, 0);
        m_gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
        m_gl->glReadPixels(0, 0, canvas.width(), canvas.height(), GL_RGBA, GL_UNSIGNED_BYTE,
                           pixels.data());
        int left = -1;
        int top = -1;
        int right = -1;
        int bottom = -1;
        for (int y = 0; y < canvas.height(); ++y) {
            for (int x = 0; x < canvas.width(); ++x) {
                const int offset = (y * canvas.width() + x) * 4;
                const bool lit = pixels.at(offset) > 8 || pixels.at(offset + 1) > 8
                                 || pixels.at(offset + 2) > 8;
                if (!lit) {
                    continue;
                }
                ++content;
                if (left < 0 || x < left) {
                    left = x;
                }
                if (right < x) {
                    right = x;
                }
                if (top < 0 || y < top) {
                    top = y;
                }
                if (bottom < y) {
                    bottom = y;
                }
            }
        }
        if (left >= 0) {
            box = QRect(QPoint(left, top), QPoint(right, bottom));
        }
    }

    m_gl->glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    m_gl->glViewport(prevViewport[0], prevViewport[1], prevViewport[2], prevViewport[3]);
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
    if (fbo != 0) {
        m_gl->glDeleteFramebuffers(1, &fbo);
    }
    if (color != 0) {
        m_gl->glDeleteTextures(1, &color);
    }

    std::printf("[align] %s: canvas=%dx%d src=%dx%d dest=(%d,%d %dx%d) fbo=%s bbox=(%d,%d %dx%d) "
                "内容像素=%d 边距 L=%d R=%d T=%d B=%d\n",
                label, canvas.width(), canvas.height(), m_src.width(), m_src.height(), dest.x(),
                dest.y(), dest.width(), dest.height(),
                status == GL_FRAMEBUFFER_COMPLETE ? "ok" : "FAIL", box.x(), box.y(), box.width(),
                box.height(), content, box.isValid() ? box.left() : -1,
                box.isValid() ? canvas.width() - 1 - box.right() : -1,
                box.isValid() ? box.top() : -1,
                box.isValid() ? canvas.height() - 1 - box.bottom() : -1);
    std::fflush(stdout);
    return box;
}

void RenderGLWidget::checkScalingRecipes()
{
    if (!m_gl || m_texture == 0 || m_src.isEmpty()) {
        std::printf("[recipe] 跳过：还没有可用输入纹理\n");
        return;
    }
    const QVector<magpiefx::EffectEntry> catalog = magpiefx::scanDefaultDirectories();

    // 1) 配方层逐效果缩放类型：Normal / Absolute / Fit / Fill
    {
        magpiefx::Pipeline probe;
        probe.setCatalog(catalog);
        probe.setRendererSize(QSize(1280, 720));
        probe.setFullscreen(true);

        QVector<magpiefx::EffectOption> chain;
        auto add = [&chain](const char* name, magpiefx::ScalingType type, double sx, double sy) {
            magpiefx::EffectOption option;
            option.name = QString::fromLatin1(name);
            option.scalingType = type;
            option.scale = QSizeF(sx, sy);
            chain.append(option);
        };
        add("Bilinear", magpiefx::ScalingType::Normal, 2.0, 2.0);
        add("CAS/CAS", magpiefx::ScalingType::Absolute, 800.0, 600.0);
        add("Deband", magpiefx::ScalingType::Fit, 1.0, 1.0);
        add("Bilinear", magpiefx::ScalingType::Fill, 1.0, 1.0);

        probe.setChain(chain);
        bool ok = false;
        if (probe.errors().isEmpty()) {
            ok = probe.render(m_gl, m_texture, m_src);
        }
        if (!ok) {
            std::printf("[recipe] 配方链渲染失败：%s\n",
                        probe.errors().join(QStringLiteral("; ")).toUtf8().constData());
            probe.release();
            return;
        }
        const QVector<magpiefx::EffectStage> stages = probe.stages();
        for (const magpiefx::EffectStage& stage : stages) {
            std::printf("[recipe] %-12s %-8s canScale=%s %dx%d -> %dx%d\n",
                        stage.name.toUtf8().constData(),
                        magpiefx::scalingTypeName(stage.scalingType).toUtf8().constData(),
                        stage.canScale ? "yes" : "no", stage.inputSize.width(),
                        stage.inputSize.height(), stage.outputSize.width(),
                        stage.outputSize.height());
        }
        const QSize expect0(m_src.width() * 2, m_src.height() * 2);
        const QSize expect1(800, 600);
        const double fitFactor = qMin(1280.0 / 800.0, 720.0 / 600.0);
        const QSize expect2(int(std::lround(800 * fitFactor)), int(std::lround(600 * fitFactor)));
        const QSize expect3(1280, 720);
        const bool ok0 = stages.size() > 0 && stages.at(0).outputSize == expect0;
        const bool ok1 = stages.size() > 1 && stages.at(1).outputSize == expect1;
        const bool ok2 = stages.size() > 2 && stages.at(2).outputSize == expect2;
        const bool ok3 = stages.size() > 3 && stages.at(3).outputSize == expect3;
        std::printf("[recipe] 期望: Normal 2x -> %dx%d (%s) | Absolute -> %dx%d (%s) | Fit -> %dx%d "
                    "(%s) | Fill -> %dx%d (%s)\n",
                    expect0.width(), expect0.height(), ok0 ? "ok" : "FAIL", expect1.width(),
                    expect1.height(), ok1 ? "ok" : "FAIL", expect2.width(), expect2.height(),
                    ok2 ? "ok" : "FAIL", expect3.width(), expect3.height(), ok3 ? "ok" : "FAIL");
        std::printf("[recipe] GAP-001 每效果缩放类型: %s\n",
                    (ok0 && ok1 && ok2 && ok3) ? "PASS" : "FAIL");
        std::fflush(stdout);
        probe.release();
    }

    // 2) 效果自带 OUTPUT 尺寸时忽略配方（canScale=false）
    {
        const QString dir = QDir::tempPath() + QStringLiteral("/ws-recipe-%1")
                            .arg(QCoreApplication::applicationPid());
        QDir().mkpath(dir);
        const QString path = dir + QStringLiteral("/FixedSize.glsl");
        {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
                std::printf("[recipe] 无法写入临时效果 %s\n", path.toUtf8().constData());
                return;
            }
            file.write(kFixedSizeEffect);
        }
        const QVector<magpiefx::EffectEntry> fixedCatalog = magpiefx::scanDirectory(dir);
        QVector<magpiefx::EffectEntry> mixed = catalog;
        mixed += fixedCatalog;

        magpiefx::Pipeline probe;
        probe.setCatalog(mixed);
        probe.setRendererSize(QSize(1280, 720));
        QVector<magpiefx::EffectOption> chain;
        magpiefx::EffectOption option;
        option.name = QStringLiteral("FixedSize");
        option.scalingType = magpiefx::ScalingType::Normal;
        option.scale = QSizeF(2.0, 2.0);
        chain.append(option);
        probe.setChain(chain);
        bool ok = probe.errors().isEmpty() && probe.render(m_gl, m_texture, m_src);
        if (!ok) {
            std::printf("[recipe] FixedSize（自带 OUTPUT 尺寸）渲染失败：%s\n",
                        probe.errors().join(QStringLiteral("; ")).toUtf8().constData());
        } else {
            const QVector<magpiefx::EffectStage> stages = probe.stages();
            const QSize expected(m_src.width() * 3, m_src.height() * 2);
            const bool declared = !stages.isEmpty() && stages.first().outputSize == expected;
            const bool canScale = !stages.isEmpty() && !stages.first().canScale;
            std::printf("[recipe] FixedSize canScale=%s %dx%d -> %dx%d（期望 %dx%d，配方 2x 被忽略）\n",
                        canScale ? "no" : "yes",
                        stages.isEmpty() ? 0 : stages.first().inputSize.width(),
                        stages.isEmpty() ? 0 : stages.first().inputSize.height(),
                        stages.isEmpty() ? 0 : stages.first().outputSize.width(),
                        stages.isEmpty() ? 0 : stages.first().outputSize.height(), expected.width(),
                        expected.height());
            std::printf("[recipe] GAP-001 自带尺寸忽略配方: %s\n",
                        (declared && canScale) ? "PASS" : "FAIL");
        }
        std::fflush(stdout);
        probe.release();
        QDir(dir).removeRecursively();
    }
}

void RenderGLWidget::runRenderLayerChecks(unsigned int texture)
{
    m_checksDone = true;
    const QSize canvas(960, 400);
    const QRect topLeftBox = checkAlignment(texture, "topLeft", Alignment::TopLeft, canvas);
    const QRect centerBox = checkAlignment(texture, "center", Alignment::Center, canvas);
    const int leftMargin = centerBox.isValid() ? centerBox.left() : -1;
    const int rightMargin = centerBox.isValid() ? canvas.width() - 1 - centerBox.right() : -1;
    const bool topLeftOk = topLeftBox.isValid() && topLeftBox.left() <= 1 && topLeftBox.top() <= 1
                           && topLeftBox.right() < canvas.width() - 8;
    const bool centerOk = centerBox.isValid() && leftMargin > 8
                          && std::abs(leftMargin - rightMargin) <= 1;
    std::printf("[align] GAP-005: topLeft 包围盒起点=(%d,%d)（期望≈(0,0)）%s  center 左右边距=%d/%d"
                "（期望对称）%s\n",
                topLeftBox.x(), topLeftBox.y(), topLeftOk ? "ok" : "FAIL", leftMargin, rightMargin,
                centerOk ? "ok" : "FAIL");
    std::printf("[align] GAP-005 对齐检查: %s\n", (topLeftOk && centerOk) ? "PASS" : "FAIL");

    // 九宫格 destRect：Fit 必然填满一个轴，所以给两个画布，横向留边与纵向留边各展示一遍。
    const char* names[9] = {"topLeft",  "topCenter", "topRight", "left",  "center",
                            "right",     "bottomLeft", "bottomCenter", "bottomRight"};
    const QSize canvases[2] = {canvas, QSize(800, 800)};
    for (const QSize& probe : canvases) {
        std::printf("[align] 九宫格 destRect（canvas %dx%d src %dx%d）:\n", probe.width(),
                    probe.height(), m_src.width(), m_src.height());
        for (int i = 0; i < 9; ++i) {
            const QRect rect = destRectFor(probe, static_cast<Alignment>(i));
            std::printf("[align]   %-13s dest=(%d,%d %dx%d)\n", names[i], rect.x(), rect.y(),
                        rect.width(), rect.height());
        }
    }
    std::fflush(stdout);
    checkToolbar();
    checkFrameLimit();
    checkScalingRecipes();
}

void RenderGLWidget::checkToolbar()
{
    const ToolbarState savedState = m_toolbarState;
    const QPoint savedPos = m_pointerPos;
    const bool savedInside = m_pointerInside;
    const bool savedVisible = m_toolbarVisible;
    const qint64 savedHideAt = m_toolbarHideAtNs;

    m_toolbarState = ToolbarState::Off;
    updateToolbarVisibility(0);
    const bool offHidden = !m_toolbarVisible;

    m_toolbarState = ToolbarState::Always;
    updateToolbarVisibility(0);
    const bool alwaysShown = m_toolbarVisible;

    m_toolbarState = ToolbarState::AutoHide;
    m_toolbarVisible = false;
    m_toolbarHideAtNs = -1;
    m_pointerInside = true;
    m_pointerPos = QPoint(width() / 2, 4);
    updateToolbarVisibility(1000000LL);
    const bool nearTopShown = m_toolbarVisible;

    m_pointerPos = QPoint(width() / 2, 300);
    m_toolbarHideAtNs = -1;
    updateToolbarVisibility(1000000000LL);
    const bool stillShownAfterLeaving = m_toolbarVisible;
    updateToolbarVisibility(1000000000LL + 2100000000LL);
    const bool hiddenAfter2s = !m_toolbarVisible;

    const ToolbarLayout layout = toolbarLayoutFor(width());
    const ToolbarAction stopAction = toolbarActionAt(layout.buttons[0].center());
    const ToolbarAction scaleAction = toolbarActionAt(layout.buttons[1].center());
    const ToolbarAction hudAction = toolbarActionAt(layout.buttons[2].center());
    const ToolbarAction shotAction = toolbarActionAt(layout.buttons[3].center());
    const ToolbarAction windowedAction = toolbarActionAt(layout.buttons[4].center());
    const bool outsideBar = toolbarActionAt(QPoint(4, 4)) == ToolbarAction::NoAction
                            && toolbarActionAt(QPoint(width() / 2, height() / 2))
                                   == ToolbarAction::NoAction;

    m_toolbarState = savedState;
    m_pointerPos = savedPos;
    m_pointerInside = savedInside;
    m_toolbarVisible = savedVisible;
    m_toolbarHideAtNs = savedHideAt;

    QImage image(qMax(width(), layout.bar.right() + 8), layout.bar.bottom() + 8,
                 QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing, true);
        paintToolbar(painter);
    }
    int lit = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 0) {
                ++lit;
            }
        }
    }
    // 沙箱里 /tmp 可能不可见，落盘目录优先取 WS_DUMP，其次程序目录，便于人工核对。
    const QString dumpDir = qEnvironmentVariable("WS_DUMP");
    const QString path = (dumpDir.isEmpty() ? QCoreApplication::applicationDirPath() : dumpDir)
                         + QStringLiteral("/ws-toolbar.png");
    if (!image.save(path)) {
        std::printf("[toolbar] 无法写入 %s\n", path.toUtf8().constData());
    }

    std::printf("[toolbar] 三态: Off->隐藏=%s Always->显示=%s AutoHide(指针 y=4)->显示=%s "
                "离开顶部后立即=%s 2.1s 后->隐藏=%s\n",
                offHidden ? "ok" : "FAIL", alwaysShown ? "ok" : "FAIL",
                nearTopShown ? "ok" : "FAIL", stillShownAfterLeaving ? "ok" : "FAIL",
                hiddenAfter2s ? "ok" : "FAIL");
    std::printf("[toolbar] 按钮命中: 停止=%s 等比/整数=%s HUD=%s 截图=%s 全屏/窗口=%s 条外被吃掉=%s | 绘制到 %s 非透明像素=%d\n",
                stopAction == ToolbarAction::Stop ? "ok" : "FAIL",
                scaleAction == ToolbarAction::ToggleScale ? "ok" : "FAIL",
                hudAction == ToolbarAction::ToggleHud ? "ok" : "FAIL",
                shotAction == ToolbarAction::Screenshot ? "ok" : "FAIL",
                windowedAction == ToolbarAction::ToggleWindowed ? "ok" : "FAIL",
                outsideBar ? "ok" : "FAIL", path.toUtf8().constData(), lit);
    const bool pass = offHidden && alwaysShown && nearTopShown && stillShownAfterLeaving
                      && hiddenAfter2s && stopAction == ToolbarAction::Stop
                      && scaleAction == ToolbarAction::ToggleScale
                      && hudAction == ToolbarAction::ToggleHud
                      && shotAction == ToolbarAction::Screenshot
                      && windowedAction == ToolbarAction::ToggleWindowed && outsideBar && lit > 0;
    std::printf("[toolbar] GAP-009 工具栏三态与按钮: %s\n", pass ? "PASS" : "FAIL");
    std::fflush(stdout);
}

void RenderGLWidget::checkFrameLimit()
{
    const bool savedEnabled = m_limitEnabled;
    const int savedMax = m_maxFps;

    setFrameRateLimit(true, 5);
    const int clampedLow = m_maxFps;
    setFrameRateLimit(true, 5000);
    const int clampedHigh = m_maxFps;

    setFrameRateLimit(true, 60);
    const qint64 p60 = m_periodNs;
    setFrameRateLimit(true, 30);
    const qint64 p30 = m_periodNs;
    setFrameRateLimit(true, 15);
    const qint64 p15 = m_periodNs;

    // 绝对时间累积：长时间静止后第一个截止 = now + period（不补帧、不漂移）。
    setFrameRateLimit(true, 30);
    m_nextPresentNs = 0;
    advancePresentDeadline(0);
    const qint64 firstDeadline = m_nextPresentNs;
    m_nextPresentNs = 0;
    advancePresentDeadline(10000000000LL);
    const qint64 afterStall = m_nextPresentNs;
    const bool noBurst = afterStall - 10000000000LL == p30;
    const bool firstOk = firstDeadline == p30;

    setFrameRateLimit(savedEnabled, savedMax);

    auto msText = [](qint64 ns) {
        return QString::number(double(ns) / 1.0e6, 'f', 2);
    };
    std::printf("[limit] GAP-004 夹取: 请求 5 -> %d，请求 5000 -> %d（配置区间 10~1000）\n", clampedLow,
                clampedHigh);
    std::printf("[limit] GAP-004 周期: 60fps=%sms 30fps=%sms 15fps=%sms\n",
                msText(p60).toUtf8().constData(), msText(p30).toUtf8().constData(),
                msText(p15).toUtf8().constData());
    std::printf("[limit] GAP-004 绝对累积: 首帧截止=+%sms；静止 10s 后首个截止=10s+%sms（不补帧）\n",
                msText(firstDeadline).toUtf8().constData(),
                msText(afterStall - 10000000000LL).toUtf8().constData());
    std::printf("[limit] GAP-004 限帧逻辑: %s\n",
                (clampedLow == 10 && clampedHigh == 1000 && noBurst && firstOk) ? "PASS" : "FAIL");
    std::fflush(stdout);
}

void RenderGLWidget::paintGL()
{
    if (!m_gl) {
        return;
    }
    const qint64 now = m_presentClock.nsecsElapsed();
    updateToolbarVisibility(now);

    const bool hudDue = m_hud && (now - m_lastHudNs >= 250LL * 1000 * 1000);
    const bool cursorDue = m_cursorVisible && m_cursorDirty;
    if (!m_forceRepaint && !m_frameDirty) {
        // 静止：不重跑效果链，也不上屏（DEBT-002）；HUD 文本允许 4Hz 重绘。
        // 光标移动只重画「最后一帧 + 覆盖层」，同样不触发效果链。
        if ((!hudDue && !cursorDue) || m_lastTexture == 0 || m_dest.isEmpty()) {
            ++m_idlePaints;
            reportStats(now);
            return;
        }
        m_gl->glClear(GL_COLOR_BUFFER_BIT);
        present(m_lastTexture);
        ++m_presents;
        ++m_hudPresents;
        if (m_hud || m_toolbarVisible || m_cursorVisible) {
            QPainter painter(this);
            painter.setRenderHint(QPainter::Antialiasing, true);
            if (m_hud) {
                paintHud(painter);
            }
            if (m_toolbarVisible) {
                paintToolbar(painter);
            }
            paintCursor(painter);
            painter.end();
        }
        if (hudDue) {
            m_lastHudNs = now;
        }
        m_cursorDirty = false;
        reportStats(now);
        return;
    }

    if (!m_forceRepaint && now < m_nextPresentNs) {
        // 限帧（GAP-004）：绝对时间累积判定，不用“每帧 sleep(1/maxFps)”。
        reportStats(now);
        return;
    }
    advancePresentDeadline(now);

    QElapsedTimer frameClock;
    frameClock.start();

    m_gl->glClear(GL_COLOR_BUFFER_BIT);
    applyPendingChain();
    uploadFrame();
    computeDest();

    bool ranChain = false;
    if (m_pipeline && m_texture != 0 && !m_dest.isEmpty() && !m_src.isEmpty()) {
        m_pipeline->setRendererSize(m_dest.size());
        m_pipeline->setOutputAlignment(m_alignment);
        m_pipeline->setFullscreen(true);
        if (m_pipeline->render(m_gl, m_texture, m_src)) {
            m_outputSize = m_pipeline->outputSize();
            m_gl->glMemoryBarrier(GL_ALL_BARRIER_BITS);
            present(m_pipeline->outputTexture());
            m_lastTexture = m_pipeline->outputTexture();
            ranChain = true;
            if (!m_pipelineErrors.isEmpty()) {
                m_pipelineErrors.clear();
            }
        } else {
            m_pipelineErrors = m_pipeline->errors();
            m_lastTexture = 0;
            if (m_pipelineErrors.isEmpty()) {
                m_pipelineErrors << QStringLiteral("Pipeline::render 失败（无错误文本）");
            }
        }
    }

    const GLenum error = m_gl->glGetError();
    if (error != GL_NO_ERROR) {
        m_glError = int(error);
    }

    if (ranChain) {
        const double ms = double(frameClock.nsecsElapsed()) / 1.0e6;
        m_frameMs = m_frameMs <= 0.0 ? ms : m_frameMs * 0.85 + ms * 0.15;
    }

    m_forceRepaint = false;
    ++m_presents;
    if (ranChain) {
        ++m_chainRuns;
    }
    m_lastHudNs = now;
    updateFps();

    if (m_hud || m_toolbarVisible || m_cursorVisible) {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing, true);
        if (m_hud) {
            paintHud(painter);
        }
        if (m_toolbarVisible) {
            paintToolbar(painter);
        }
        paintCursor(painter);
        painter.end();
    }
    m_cursorDirty = false;

    reportStats(now);

    if (m_checksPending && !m_checksDone && m_lastTexture != 0) {
        runRenderLayerChecks(m_lastTexture);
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

RenderView::RenderView(QWidget* parent)
    : QWidget(parent)
{
    m_gl = new RenderGLWidget(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addWidget(m_gl);
    m_logClock.start();
}

void RenderView::setAspectConstraint(const QSize& sourceSize)
{
    m_aspect = sourceSize.isValid() ? sourceSize : QSize();
    m_lastGood = QSize();
    applyWindowHints();
    applyAspectHint();
    enforceAspect();
}

void RenderView::setWindowedMode(bool windowed)
{
    m_windowed = windowed;
    if (m_gl) {
        m_gl->setWindowed(windowed);
    }
}

void RenderView::applyWindowHints()
{
    if (m_aspect.isEmpty()) {
        setMinimumSize(1, 1);
        setSizeIncrement(0, 0);
        if (QWindow* window = windowHandle()) {
            window->setSizeIncrement(QSize(0, 0));
            window->setBaseSize(QSize(0, 0));
        }
        return;
    }
    setMinimumSize(320, 200);
    // 把宽高比化成「增量」：WM 据此在拖拽时按比例吸附（baseSize=0 -> 尺寸是增量的整数倍）。
    const int divisor = int(std::gcd(m_aspect.width(), m_aspect.height()));
    const QSize increment(qMax(1, m_aspect.width() / divisor), qMax(1, m_aspect.height() / divisor));
    setSizeIncrement(increment);
    if (QWindow* window = windowHandle()) {
        window->setSizeIncrement(increment);
        window->setBaseSize(QSize(0, 0));
    }
}

void RenderView::applyAspectHint()
{
    // Qt 只暴露 sizeIncrement，没有暴露 X11 的 PAspect。用户交互式拖拽窗口时，
    // WM 直接按 min=max=宽高比 约束，比在 resizeEvent 里反复纠正更准（也不会抖）。
    // 注意要先把 Qt 自己写的 hints 读出来再合并，否则会丢掉 sizeIncrement 等设置。
    Display* display = hintDisplay();
    const WId window = winId();
    if (!display || window == 0) {
        return;
    }
    XSizeHints hints{};
    long supplied = 0;
    if (!XGetWMNormalHints(display, window, &hints, &supplied)) {
        hints = XSizeHints{};
    }
    if (m_aspect.isEmpty()) {
        hints.flags &= ~PAspect;
    } else {
        hints.flags |= PAspect;
        hints.min_aspect.x = m_aspect.width();
        hints.min_aspect.y = m_aspect.height();
        hints.max_aspect.x = m_aspect.width();
        hints.max_aspect.y = m_aspect.height();
    }
    XSetWMNormalHints(display, window, &hints);
    XFlush(display);
}

void RenderView::enforceAspect()
{
    if (m_aspect.isEmpty() || m_adjusting) {
        return;
    }
    const int wid = width();
    const int hei = height();
    if (wid < 2 || hei < 2) {
        return;
    }
    // 以「变化更大的一边」为准修正另一边：用户横向拖就以宽度定高，纵向拖就以高度定宽。
    const QSize previous = m_lastGood.isValid() ? m_lastGood : QSize(wid, hei);
    const int deltaW = qAbs(wid - previous.width());
    const int deltaH = qAbs(hei - previous.height());
    int fixedW = wid;
    int fixedH = hei;
    if (deltaH > deltaW) {
        fixedW = qMax(2, int(std::lround(double(hei) * m_aspect.width() / m_aspect.height())));
    } else {
        fixedH = qMax(2, int(std::lround(double(wid) * m_aspect.height() / m_aspect.width())));
    }
    if (fixedW != wid || fixedH != hei) {
        m_adjusting = true;
        resize(fixedW, fixedH);
        m_adjusting = false;
        if (width() != fixedW || height() != fixedH) {
            // WM 不接受（例如 KWin 的增量吸附落在别的尺寸）：以 WM 给的尺寸重新对齐一次。
            m_adjusting = true;
            resize(fixedW, fixedH);
            m_adjusting = false;
        }
    }
    m_lastGood = size();
    logGeometry("resize");
}

void RenderView::logGeometry(const char* reason)
{
    const qint64 now = m_logClock.nsecsElapsed();
    if (reason != nullptr && std::strcmp(reason, "resize") == 0 && now - m_lastLogNs < 120000000LL) {
        return; // 拖拽期间 ConfigureNotify 很密集，限到 8Hz
    }
    m_lastLogNs = now;
    const QRect frame = frameGeometry();
    const QRect content = m_gl ? m_gl->contentRect() : QRect();
    const double ratio = height() > 0 ? double(width()) / double(height()) : 0.0;
    const double wantRatio =
        m_aspect.isEmpty() ? 0.0 : double(m_aspect.width()) / double(m_aspect.height());
    std::printf("[window] %s 客户区=%dx%d 外框=%dx%d+%d+%d 画面落点=%dx%d+%d+%d 宽高比=%.4f 期望=%.4f 偏差=%+.2f%% "
                "约束=%s 模式=%s\n",
                reason == nullptr ? "?" : reason, width(), height(), frame.width(), frame.height(),
                frame.x(), frame.y(), content.width(), content.height(), content.x(), content.y(),
                ratio, wantRatio,
                wantRatio > 0.0 ? (ratio / wantRatio - 1.0) * 100.0 : 0.0,
                m_aspect.isEmpty()
                    ? "无"
                    : (QStringLiteral("%1:%2").arg(m_aspect.width()).arg(m_aspect.height()).toUtf8()
                           .constData()),
                m_windowed ? "窗口化" : "全屏");
    std::fflush(stdout);
}

void RenderView::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    if (m_aspect.isEmpty()) {
        if (m_windowed) {
            logGeometry("resize");
        }
        return;
    }
    enforceAspect();
}

void RenderView::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    applyWindowHints(); // 窗口句柄此时才存在，sizeIncrement/PAspect 要在这之后下发
    applyAspectHint();
    logGeometry("show");
}
