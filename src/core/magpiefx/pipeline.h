#pragma once

#include "effect_desc.h"
#include "parser.h"

#include <QImage>
#include <QSize>
#include <QStringList>
#include <QVector>

#include <memory>
#include <vector>

QT_BEGIN_NAMESPACE
class QOpenGLFunctions_4_3_Core;
QT_END_NAMESPACE

namespace magpiefx {

class EffectDrawer;

//! 单个通道的 GPU 耗时（上一帧异步采集值）。
struct EffectPassTiming {
    QString effect;
    int pass = 0;
    double ms = 0.0;
};

//! 单个中间通道的输出帧截图。
struct PassCapture {
    QString effect;
    int pass = 0;
    QString textureName;
    QSize size;
    QImage image;
};

//! 输出画面在渲染区里的九宫格对齐（对齐 Magpie 语义）。
//! 链内各效果按渲染区=渲染区尺寸做 Fill/Fit 计算，对齐本身只影响最后的呈现位置；
//! 数值与配置里的 outputAlignment 字符串一一对应（topLeft/topCenter/.../bottomRight）。
enum class OutputAlignment {
    TopLeft,
    TopCenter,
    TopRight,
    Left,
    Center,
    Right,
    BottomLeft,
    BottomCenter,
    BottomRight,
};

QString outputAlignmentName(OutputAlignment alignment);
bool outputAlignmentFromName(const QString& name, OutputAlignment* out);

//! 链上每一级的实际尺寸（含自动追加的 Bicubic）。
struct EffectStage {
    QString name;
    QSize inputSize;
    QSize outputSize;
    int passCount = 0;
    bool injected = false;
    //! 配方层缩放类型（GAP-001）。
    ScalingType scalingType = ScalingType::Normal;
    //! 效果自带 WIDTH/HEIGHT 时为 false：配方层的 scalingType/scale 被忽略。
    bool canScale = true;
    //! 是否启用了原生 FP16 SPIR-V 路径。
    bool fp16 = false;
};

//! 效果链管线：逐级尺寸、自动补 Bicubic、逐通道 GPU 计时、尺寸变化时就地重建纹理。
//! 所有 GL 调用要求调用方已 makeCurrent。
class Pipeline {
public:
    Pipeline();
    ~Pipeline();

    Pipeline(const Pipeline&) = delete;
    Pipeline& operator=(const Pipeline&) = delete;

    void setCatalog(const QVector<EffectEntry>& catalog);
    const QVector<EffectEntry>& catalog() const { return m_catalog; }

    //! 设置效果链（只做解析/校验，GL 资源在首次 render 时创建）。
    bool setChain(const QVector<EffectOption>& chain);
    const QVector<EffectOption>& chain() const { return m_chainOptions; }

    void setRendererSize(const QSize& size);
    QSize rendererSize() const { return m_rendererSize; }
    void setFullscreen(bool fullscreen);
    bool fullscreen() const { return m_fullscreen; }
    //! 输出对齐（GAP-005）。不影响链内尺寸，只影响呈现位置；由 RenderGLWidget 消费。
    void setOutputAlignment(OutputAlignment alignment);
    OutputAlignment outputAlignment() const { return m_alignment; }

    void setInlineParams(bool on);
    bool inlineParams() const { return m_inlineParams; }

    bool render(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture, const QSize& inputSize);
    bool capturePassOutputs(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture,
                            const QSize& inputSize, QVector<PassCapture>* out);

    unsigned int outputTexture() const { return m_outputTexture; }
    QSize outputSize() const { return m_outputSize; }

    QVector<EffectPassTiming> lastTimings() const { return m_lastTimings; }
    //! 非阻塞地尝试采集上一帧的计时（render 内部也会调用）。
    void pollTimings();

    QVector<EffectStage> stages() const { return m_stages; }
    //! 是否处于软件渲染器的同步计时回退模式（查询区间内含 glFinish）。
    bool synchronousTiming() const { return m_syncTiming; }
    QString glRenderer() const { return m_renderer; }
    const QStringList& errors() const { return m_errors; }

    //! 整链编译次数 / 尺寸就地重建次数（DEBT-005：尺寸变化不应增加 buildCount）。
    int buildCount() const { return m_buildCount; }
    int rebuildCount() const { return m_rebuildCount; }

    void release();

private:
    struct Item {
        EffectEntry entry;
        EffectOption option;
        EffectDesc desc;
        std::unique_ptr<EffectDrawer> drawer;
        bool injected = false;
    };

    bool build(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize);
    //! 只重建纹理、复用已编译 program 的尺寸更新路径；失败时调用方退回 build()。
    bool resizeInPlace(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize);
    bool appendInjectedBicubic(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize);
    bool setupTimingQueries(QOpenGLFunctions_4_3_Core* gl);
    void logRebuild(const QSize& inputSize, int previousRebuilds);
    void destroyQueries();
    int totalPasses() const;

    mutable bool m_catalogLoaded = false;
    QVector<EffectEntry> m_catalog;

    QVector<EffectOption> m_chainOptions;
    QVector<EffectDesc> m_chainDescs;
    QStringList m_errors;

    QSize m_rendererSize;
    bool m_fullscreen = true;
    OutputAlignment m_alignment = OutputAlignment::Center;
    bool m_inlineParams = false;

    QOpenGLFunctions_4_3_Core* m_gl = nullptr;
    std::vector<std::unique_ptr<Item>> m_items;
    QVector<EffectStage> m_stages;
    QVector<EffectPassTiming> m_timingLabels;
    QVector<EffectPassTiming> m_lastTimings;
    QString m_renderer;

    bool m_built = false;
    bool m_dirty = true;
    QSize m_builtInputSize;
    QSize m_builtRendererSize;
    bool m_builtFullscreen = true;
    int m_buildCount = 0;
    int m_rebuildCount = 0;

    unsigned int m_outputTexture = 0;
    QSize m_outputSize;

    bool m_timingEnabled = false;
    bool m_syncTiming = false;
    std::vector<unsigned int> m_queries[2];
    bool m_setIssued[2] = {false, false};
    bool m_setCollected[2] = {true, true};
    int m_writeSet = 0;
};

} // namespace magpiefx
