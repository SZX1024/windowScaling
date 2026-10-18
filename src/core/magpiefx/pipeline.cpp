#include "pipeline.h"

#include "effect_drawer.h"

#include <QElapsedTimer>
#include <QOpenGLFunctions_4_3_Core>

#include <algorithm>

namespace magpiefx {

Pipeline::Pipeline() = default;

Pipeline::~Pipeline() = default;

void Pipeline::setCatalog(const QVector<EffectEntry>& catalog)
{
    m_catalog = catalog;
    m_catalogLoaded = true;
    m_dirty = true;
}

void Pipeline::setRendererSize(const QSize& size)
{
    if (size == m_rendererSize) {
        return;
    }
    m_rendererSize = size;
    m_dirty = true;
}

void Pipeline::setFullscreen(bool fullscreen)
{
    if (fullscreen == m_fullscreen) {
        return;
    }
    m_fullscreen = fullscreen;
    m_dirty = true;
}

bool Pipeline::setChain(const QVector<EffectOption>& chain)
{
    m_errors.clear();
    m_chainOptions = chain;
    m_chainDescs.clear();
    m_dirty = true;

    if (!m_catalogLoaded) {
        m_catalog = scanDefaultDirectories();
        m_catalogLoaded = true;
    }

    for (const EffectOption& option : chain) {
        const EffectEntry* entry = findEffect(m_catalog, option.name);
        if (!entry) {
            m_errors.append(QStringLiteral("效果链中的 '%1' 未找到（effects/ 或用户目录）").arg(option.name));
            m_chainDescs.append(EffectDesc());
            continue;
        }
        EffectDesc desc;
        ParseResult result;
        if (!loadEffect(*entry, &desc, &result)) {
            m_errors.append(QStringLiteral("效果 '%1' 解析失败：\n%2").arg(option.name, result.toString()));
            m_chainDescs.append(EffectDesc());
            continue;
        }
        m_chainDescs.append(desc);
    }

    return m_errors.isEmpty();
}

int Pipeline::totalPasses() const
{
    int total = 0;
    for (const auto& item : m_items) {
        total += item->drawer ? item->drawer->passCount() : 0;
    }
    return total;
}

void Pipeline::destroyQueries()
{
    if (!m_gl) {
        return;
    }
    for (int set = 0; set < 2; ++set) {
        for (unsigned int query : m_queries[set]) {
            if (query != 0) {
                m_gl->glDeleteQueries(1, &query);
            }
        }
        m_queries[set].clear();
        m_setIssued[set] = false;
        m_setCollected[set] = true;
    }
    m_writeSet = 0;
}

bool Pipeline::build(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize)
{
    m_gl = gl;
    m_errors.clear();

    for (auto& item : m_items) {
        if (item->drawer) {
            item->drawer->release();
        }
    }
    m_items.clear();
    m_stages.clear();
    m_timingLabels.clear();
    m_lastTimings.clear();
    destroyQueries();
    m_timingEnabled = false;

    if (m_chainOptions.isEmpty()) {
        m_built = true;
        m_builtInputSize = inputSize;
        m_builtRendererSize = m_rendererSize;
        m_builtFullscreen = m_fullscreen;
        m_dirty = false;
        return true;
    }

    QSize size = inputSize;
    for (int i = 0; i < m_chainOptions.size(); ++i) {
        const EffectOption& option = m_chainOptions.at(i);
        const EffectDesc& desc = m_chainDescs.at(i);
        if (desc.passes.isEmpty()) {
            if (m_errors.isEmpty()) {
                m_errors.append(QStringLiteral("效果 '%1' 没有可用通道").arg(option.name));
            }
            return false;
        }

        auto item = std::make_unique<Item>();
        item->entry = findEffect(m_catalog, option.name) ? *findEffect(m_catalog, option.name) : EffectEntry();
        item->option = option;
        item->desc = desc;
        item->drawer = std::make_unique<EffectDrawer>();

        QStringList errors;
        if (!item->drawer->initialize(gl, desc, option, size, m_rendererSize, &errors)) {
            m_errors += errors;
            return false;
        }

        EffectStage stage;
        stage.name = option.name;
        stage.inputSize = size;
        stage.outputSize = item->drawer->outputSize();
        stage.passCount = item->drawer->passCount();
        stage.injected = false;
        m_stages.append(stage);

        for (const EffectPass& pass : desc.passes) {
            EffectPassTiming label;
            label.effect = option.name;
            label.pass = pass.index;
            m_timingLabels.append(label);
        }

        size = item->drawer->outputSize();
        m_items.push_back(std::move(item));
    }

    // 链末与渲染区不等时自动追加 Bicubic（全屏 Fit / 窗口 Fill）
    if (m_rendererSize.isValid() && size != m_rendererSize) {
        const EffectEntry* bicubic = findEffect(m_catalog, QStringLiteral("Bicubic"));
        EffectDesc desc;
        if (!bicubic) {
            m_errors.append(QStringLiteral("链末输出 %1x%2 与渲染区 %3x%4 不等，需要自动追加 Bicubic，但未找到 Bicubic 效果")
                                .arg(size.width())
                                .arg(size.height())
                                .arg(m_rendererSize.width())
                                .arg(m_rendererSize.height()));
            return false;
        }
        ParseResult result;
        if (!loadEffect(*bicubic, &desc, &result)) {
            m_errors.append(QStringLiteral("自动追加 Bicubic 失败：\n%1").arg(result.toString()));
            return false;
        }

        EffectOption option;
        option.name = QStringLiteral("Bicubic");
        option.parameters.insert(QStringLiteral("B"), 0.0);
        option.parameters.insert(QStringLiteral("C"), 0.5);
        option.scalingType = m_fullscreen ? ScalingType::Fit : ScalingType::Fill;

        auto item = std::make_unique<Item>();
        item->entry = *bicubic;
        item->option = option;
        item->desc = desc;
        item->injected = true;
        item->drawer = std::make_unique<EffectDrawer>();
        QStringList errors;
        if (!item->drawer->initialize(gl, desc, option, size, m_rendererSize, &errors)) {
            m_errors += errors;
            return false;
        }

        EffectStage stage;
        stage.name = QStringLiteral("Bicubic(自动)");
        stage.inputSize = size;
        stage.outputSize = item->drawer->outputSize();
        stage.passCount = item->drawer->passCount();
        stage.injected = true;
        m_stages.append(stage);

        for (const EffectPass& pass : desc.passes) {
            EffectPassTiming label;
            label.effect = stage.name;
            label.pass = pass.index;
            m_timingLabels.append(label);
        }

        m_items.push_back(std::move(item));
    }

    // GPU 计时查询（GL_TIME_ELAPSED，双缓冲异步采集）
    {
        const char* rendererPtr = reinterpret_cast<const char*>(gl->glGetString(GL_RENDERER));
        m_renderer = rendererPtr ? QString::fromLatin1(rendererPtr) : QString();
        const QString lower = m_renderer.toLower();
        m_syncTiming = lower.contains(QLatin1String("llvmpipe")) || lower.contains(QLatin1String("softpipe"))
                       || lower.contains(QLatin1String("swrast"));
        const QByteArray override = qgetenv("WSCALING_SYNC_TIMING");
        if (!override.isEmpty()) {
            m_syncTiming = override == "1";
        }
    }

    GLint counterBits = 0;
    gl->glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &counterBits);
    if (!m_syncTiming && counterBits > 0) {
        const int passes = totalPasses();
        if (passes > 0) {
            m_timingEnabled = true;
            for (int set = 0; set < 2; ++set) {
                m_queries[set].assign(static_cast<std::size_t>(passes), 0u);
                gl->glGenQueries(passes, m_queries[set].data());
                m_setIssued[set] = false;
                m_setCollected[set] = true;
            }
        }
    }

    m_built = true;
    m_dirty = false;
    m_builtInputSize = inputSize;
    m_builtRendererSize = m_rendererSize;
    m_builtFullscreen = m_fullscreen;
    return true;
}

void Pipeline::pollTimings()
{
    if (!m_gl || !m_timingEnabled) {
        return;
    }
    const int set = m_writeSet ^ 1;
    if (!m_setIssued[set] || m_setCollected[set] || m_queries[set].empty()) {
        return;
    }

    for (unsigned int query : m_queries[set]) {
        GLuint available = 0;
        m_gl->glGetQueryObjectuiv(query, GL_QUERY_RESULT_AVAILABLE, &available);
        if (available == 0) {
            return; // 还没算完，下次再取（绝不阻塞）
        }
    }

    QVector<EffectPassTiming> timings;
    timings.reserve(static_cast<int>(m_queries[set].size()));
    for (std::size_t i = 0; i < m_queries[set].size(); ++i) {
        GLuint64 nanoseconds = 0;
        m_gl->glGetQueryObjectui64v(m_queries[set][i], GL_QUERY_RESULT, &nanoseconds);
        EffectPassTiming timing = i < static_cast<std::size_t>(m_timingLabels.size())
                                      ? m_timingLabels.at(static_cast<int>(i))
                                      : EffectPassTiming();
        timing.ms = static_cast<double>(nanoseconds) / 1000000.0;
        timings.append(timing);
    }
    m_lastTimings = timings;
    m_setCollected[set] = true;
}

bool Pipeline::render(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture, const QSize& inputSize)
{
    if (!gl) {
        return false;
    }
    m_gl = gl;

    if (m_chainOptions.isEmpty()) {
        m_outputTexture = inputTexture;
        m_outputSize = inputSize;
        m_lastTimings.clear();
        m_stages.clear();
        return true;
    }

    if (!m_built || m_dirty || inputSize != m_builtInputSize || m_rendererSize != m_builtRendererSize
        || m_fullscreen != m_builtFullscreen) {
        if (!build(gl, inputSize)) {
            return false;
        }
    }

    pollTimings();

    const int set = m_writeSet;
    const bool useQueries = m_timingEnabled && (!m_setIssued[set] || m_setCollected[set]);
    if (useQueries) {
        m_setIssued[set] = true;
        m_setCollected[set] = false;
    }

    int passCursor = 0;
    unsigned int source = inputTexture;
    QSize sourceSize = inputSize;
    QVector<EffectPassTiming> syncTimings;

    for (auto& item : m_items) {
        item->drawer->bindInput(gl, source, sourceSize);
        const int passes = item->drawer->passCount();
        for (int pass = 0; pass < passes; ++pass) {
            if (m_syncTiming) {
                // 软件渲染器（llvmpipe/softpipe）会延迟执行 dispatch，GL 查询的时间戳
                // 无法归属到正确通道；此处退化为逐通道 glFinish 实测（仅软件渲染器）。
                gl->glFinish();
                QElapsedTimer timer;
                timer.start();
                item->drawer->dispatchPass(gl, pass, true);
                gl->glFinish();
                EffectPassTiming timing = passCursor < m_timingLabels.size()
                                              ? m_timingLabels.at(passCursor)
                                              : EffectPassTiming();
                timing.ms = static_cast<double>(timer.nsecsElapsed()) / 1000000.0;
                syncTimings.append(timing);
            } else if (useQueries && passCursor < static_cast<int>(m_queries[set].size())) {
                gl->glBeginQuery(GL_TIME_ELAPSED, m_queries[set][static_cast<std::size_t>(passCursor)]);
                item->drawer->dispatchPass(gl, pass, true);
                gl->glEndQuery(GL_TIME_ELAPSED);
            } else {
                item->drawer->dispatchPass(gl, pass, true);
            }
            ++passCursor;
        }
        source = item->drawer->outputTexture();
        sourceSize = item->drawer->outputSize();
    }

    m_outputTexture = source;
    m_outputSize = sourceSize;
    if (m_syncTiming) {
        m_lastTimings = syncTimings;
    }
    m_writeSet ^= 1;
    gl->glUseProgram(0);
    return true;
}

void Pipeline::release()
{
    for (auto& item : m_items) {
        if (item->drawer) {
            item->drawer->release();
        }
    }
    m_items.clear();
    destroyQueries();
    m_built = false;
    m_dirty = true;
    m_outputTexture = 0;
    m_outputSize = QSize();
    m_stages.clear();
    m_timingLabels.clear();
    m_lastTimings.clear();
    m_timingEnabled = false;
}

} // namespace magpiefx
