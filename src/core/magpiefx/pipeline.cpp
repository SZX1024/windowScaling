#include "pipeline.h"

#include "effect_drawer.h"

#include <QElapsedTimer>
#include <QOpenGLFunctions_4_3_Core>

#include <algorithm>
#include <cstdio>

namespace magpiefx {

namespace {

const char* kAlignmentNames[] = {
    "topLeft", "topCenter", "topRight", "left",  "center",
    "right",   "bottomLeft", "bottomCenter", "bottomRight",
};

} // namespace

QString outputAlignmentName(OutputAlignment alignment)
{
    const int index = static_cast<int>(alignment);
    if (index < 0 || index > 8) {
        return QStringLiteral("center");
    }
    return QString::fromLatin1(kAlignmentNames[index]);
}

//! 归一化：去首尾空白、转小写、丢掉 '-'/'_'/空格。
//! 名字表是 camelCase（topLeft），只 toLower 后逐字比较会让六个多词名字永远匹配失败，
//! 所以两侧都先归一化再比（topLeft / top-left / top_left / TOPLEFT 等价）。
static QString normalizedAlignmentName(const QString& name)
{
    QString text = name.trimmed().toLower();
    text.remove(QLatin1Char('-'));
    text.remove(QLatin1Char('_'));
    text.remove(QLatin1Char(' '));
    return text;
}

bool outputAlignmentFromName(const QString& name, OutputAlignment* out)
{
    const QString wanted = normalizedAlignmentName(name);
    if (wanted.isEmpty()) {
        return false;
    }
    for (int i = 0; i < 9; ++i) {
        if (wanted == normalizedAlignmentName(QString::fromLatin1(kAlignmentNames[i]))) {
            if (out) {
                *out = static_cast<OutputAlignment>(i);
            }
            return true;
        }
    }
    return false;
}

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
    // 渲染区变化不再整链重建：render() 会走 resizeInPlace()（DEBT-005）。
}

void Pipeline::setFullscreen(bool fullscreen)
{
    if (fullscreen == m_fullscreen) {
        return;
    }
    m_fullscreen = fullscreen;
    // 全屏/窗口决定自动追加 Bicubic 的 Fit/Fill，属于链结构变化 -> 退化为整链重建
    // （不在热路径上：GAP-002 窗口化模式目前未实现）。
    m_dirty = true;
}

void Pipeline::setOutputAlignment(OutputAlignment alignment)
{
    m_alignment = alignment;
}

void Pipeline::setInlineParams(bool on)
{
    if (m_inlineParams == on) {
        return;
    }
    m_inlineParams = on;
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

bool Pipeline::setupTimingQueries(QOpenGLFunctions_4_3_Core* gl)
{
    destroyQueries();
    m_timingEnabled = false;
    if (!gl || m_syncTiming) {
        return false;
    }
    GLint counterBits = 0;
    gl->glGetQueryiv(GL_TIME_ELAPSED, GL_QUERY_COUNTER_BITS, &counterBits);
    if (counterBits <= 0) {
        return false;
    }
    const int passes = totalPasses();
    if (passes <= 0) {
        return false;
    }
    m_timingEnabled = true;
    for (int set = 0; set < 2; ++set) {
        m_queries[set].assign(static_cast<std::size_t>(passes), 0u);
        gl->glGenQueries(passes, m_queries[set].data());
        m_setIssued[set] = false;
        m_setCollected[set] = true;
    }
    return true;
}

//! 链末输出与渲染区不等时自动追加内置 Bicubic（全屏 Fit / 窗口 Fill）。
bool Pipeline::appendInjectedBicubic(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize)
{
    const EffectEntry* bicubic = findEffect(m_catalog, QStringLiteral("Bicubic"));
    if (!bicubic) {
        m_errors.append(QStringLiteral("链末输出 %1x%2 与渲染区 %3x%4 不等，需要自动追加 Bicubic，但未找到 Bicubic 效果")
                            .arg(inputSize.width())
                            .arg(inputSize.height())
                            .arg(m_rendererSize.width())
                            .arg(m_rendererSize.height()));
        return false;
    }
    EffectDesc desc;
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
    if (!item->drawer->initialize(gl, desc, option, inputSize, m_rendererSize, &errors)) {
        m_errors += errors;
        return false;
    }

    EffectStage stage;
    stage.name = QStringLiteral("Bicubic(自动)");
    stage.inputSize = inputSize;
    stage.outputSize = item->drawer->outputSize();
    stage.passCount = item->drawer->passCount();
    stage.injected = true;
    stage.scalingType = option.scalingType;
    stage.canScale = desc.canScale;
    m_stages.append(stage);

    for (const EffectPass& pass : desc.passes) {
        EffectPassTiming label;
        label.effect = stage.name;
        label.pass = pass.index;
        m_timingLabels.append(label);
    }

    m_items.push_back(std::move(item));
    return true;
}

void Pipeline::logRebuild(const QSize& inputSize, int previousRebuilds)
{
    std::printf("[pipeline] 尺寸变化就地重建: rebuilds %d -> %d（builds=%d 未变，program 复用=%d 通道）"
                " 输入=%dx%d 输出=%dx%d 渲染区=%dx%d\n",
                previousRebuilds, m_rebuildCount, m_buildCount, totalPasses(), inputSize.width(),
                inputSize.height(), m_outputSize.width(), m_outputSize.height(),
                m_rendererSize.width(), m_rendererSize.height());
    std::fflush(stdout);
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
        if (!item->drawer->initialize(gl, desc, option, size, m_rendererSize, &errors, m_inlineParams)) {
            m_errors += errors;
            return false;
        }

        EffectStage stage;
        stage.name = option.name;
        stage.inputSize = size;
        stage.outputSize = item->drawer->outputSize();
        stage.passCount = item->drawer->passCount();
        stage.injected = false;
        stage.scalingType = option.scalingType;
        // 效果自带 WIDTH/HEIGHT 时配方层被忽略（GAP-001 / 规格 §7.4）。
        stage.canScale = desc.canScale;
        stage.fp16 = item->drawer->isFp16();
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

    // GPU 计时模式探测（软件渲染器退化为逐通道 glFinish）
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

    if (m_rendererSize.isValid() && size != m_rendererSize) {
        if (!appendInjectedBicubic(gl, size)) {
            return false;
        }
        size = m_items.back()->drawer->outputSize();
    }

    setupTimingQueries(gl);

    m_built = true;
    m_dirty = false;
    m_builtInputSize = inputSize;
    m_builtRendererSize = m_rendererSize;
    m_builtFullscreen = m_fullscreen;
    m_outputTexture = m_items.empty() ? 0 : m_items.back()->drawer->outputTexture();
    m_outputSize = size;
    ++m_buildCount;
    int fp16Stages = 0;
    for (const EffectStage& stage : m_stages) {
        if (stage.fp16) {
            ++fp16Stages;
        }
    }
    std::printf("[pipeline] build #%d 通道=%d FP16=%d/%d 输入=%dx%d 输出=%dx%d\n",
                m_buildCount, totalPasses(), fp16Stages, static_cast<int>(m_stages.size()),
                inputSize.width(), inputSize.height(), size.width(), size.height());
    std::fflush(stdout);
    return true;
}

bool Pipeline::resizeInPlace(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize)
{
    m_gl = gl;
    m_errors.clear();

    if (m_items.empty()) {
        m_builtInputSize = inputSize;
        m_builtRendererSize = m_rendererSize;
        m_builtFullscreen = m_fullscreen;
        m_outputSize = inputSize;
        return true;
    }

    const int passesBefore = totalPasses();
    const int chainCount = m_chainOptions.size();
    if (m_items.size() < static_cast<std::size_t>(chainCount)) {
        return false;
    }

    QSize size = inputSize;
    for (int i = 0; i < chainCount; ++i) {
        Item* item = m_items[static_cast<std::size_t>(i)].get();
        QStringList errors;
        if (!item->drawer->resize(gl, size, m_rendererSize, &errors)) {
            m_errors += errors;
            return false;
        }
        if (i < m_stages.size()) {
            m_stages[i].inputSize = size;
            m_stages[i].outputSize = item->drawer->outputSize();
        }
        size = item->drawer->outputSize();
    }

    const bool needInject = m_rendererSize.isValid() && size != m_rendererSize;
    const bool hasInject = m_items.size() > static_cast<std::size_t>(chainCount);
    if (needInject) {
        if (hasInject) {
            Item* injected = m_items[static_cast<std::size_t>(chainCount)].get();
            QStringList errors;
            if (!injected->drawer->resize(gl, size, m_rendererSize, &errors)) {
                m_errors += errors;
                return false;
            }
            if (chainCount < m_stages.size()) {
                m_stages[chainCount].inputSize = size;
                m_stages[chainCount].outputSize = injected->drawer->outputSize();
            }
        } else {
            // 结构变化（需要新追加 Bicubic）：这条效果的 program 要新编译一次。
            if (!appendInjectedBicubic(gl, size)) {
                return false;
            }
        }
        size = m_items.back()->drawer->outputSize();
    } else if (hasInject) {
        Item* injected = m_items[static_cast<std::size_t>(chainCount)].get();
        if (injected->drawer) {
            injected->drawer->release();
        }
        m_items.pop_back();
        if (m_stages.size() > chainCount) {
            m_stages.removeLast();
        }
        while (m_timingLabels.size() > totalPasses()) {
            m_timingLabels.removeLast();
        }
    }

    if (totalPasses() != passesBefore) {
        setupTimingQueries(gl);
    }

    m_outputTexture = m_items.empty() ? 0 : m_items.back()->drawer->outputTexture();
    m_outputSize = size;
    m_built = true;
    m_dirty = false;
    m_builtInputSize = inputSize;
    m_builtRendererSize = m_rendererSize;
    m_builtFullscreen = m_fullscreen;
    const int previousRebuilds = m_rebuildCount;
    ++m_rebuildCount;
    logRebuild(inputSize, previousRebuilds);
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

    if (!m_built || m_dirty) {
        if (!build(gl, inputSize)) {
            return false;
        }
    } else if (inputSize != m_builtInputSize || m_rendererSize != m_builtRendererSize
               || m_fullscreen != m_builtFullscreen) {
        // 尺寸变化只重建纹理、复用已编译 program（DEBT-005）；就地重建失败才整链重来。
        if (!resizeInPlace(gl, inputSize)) {
            m_errors.clear();
            if (!build(gl, inputSize)) {
                return false;
            }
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

bool Pipeline::capturePassOutputs(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture,
                                    const QSize& inputSize, QVector<PassCapture>* out)
{
    if (!gl || !out) {
        return false;
    }
    out->clear();
    if (m_chainOptions.isEmpty()) {
        return true;
    }
    if (!m_built || m_dirty) {
        if (!build(gl, inputSize)) {
            return false;
        }
    } else if (inputSize != m_builtInputSize || m_rendererSize != m_builtRendererSize
               || m_fullscreen != m_builtFullscreen) {
        if (!resizeInPlace(gl, inputSize)) {
            m_errors.clear();
            if (!build(gl, inputSize)) {
                return false;
            }
        }
    }

    unsigned int source = inputTexture;
    QSize sourceSize = inputSize;
    for (auto& item : m_items) {
        item->drawer->bindInput(gl, source, sourceSize);
        const int passes = item->drawer->passCount();
        for (int pass = 0; pass < passes; ++pass) {
            if (!item->drawer->dispatchPass(gl, pass, true)) {
                return false;
            }
            gl->glFinish();
            const QVector<EffectDrawer::PassTarget> targets = item->drawer->passOutputTargets(pass);
            for (const EffectDrawer::PassTarget& target : targets) {
                if (target.texture == 0 || !target.size.isValid()) {
                    continue;
                }
                QImage img(target.size, QImage::Format_RGBA8888);
                gl->glBindTexture(GL_TEXTURE_2D, target.texture);
                gl->glPixelStorei(GL_PACK_ALIGNMENT, 1);
                gl->glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, img.bits());
                gl->glBindTexture(GL_TEXTURE_2D, 0);

                PassCapture cap;
                cap.effect = item->option.name;
                if (item->injected) {
                    cap.effect = QStringLiteral("Bicubic(auto)");
                }
                cap.pass = pass + 1;
                cap.textureName = target.name;
                cap.size = target.size;
                cap.image = img;
                out->append(cap);
            }
        }
        source = item->drawer->outputTexture();
        sourceSize = item->drawer->outputSize();
    }
    m_outputTexture = source;
    m_outputSize = sourceSize;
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
