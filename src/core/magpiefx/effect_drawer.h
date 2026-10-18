#pragma once

#include "compiler.h"
#include "effect_desc.h"

#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

QT_BEGIN_NAMESPACE
class QOpenGLFunctions_4_3_Core;
QT_END_NAMESPACE

namespace magpiefx {

//! 一个效果实例：持有 OUTPUT/中间纹理、采样器对象与全部通道的 GL 程序。
//! 所有 GL 调用都要求调用方已 makeCurrent。release() 必须在上下文仍当前时调用。
class EffectDrawer {
public:
    EffectDrawer();
    ~EffectDrawer();

    EffectDrawer(const EffectDrawer&) = delete;
    EffectDrawer& operator=(const EffectDrawer&) = delete;

    bool initialize(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc,
                    const EffectOption& option, const QSize& inputSize, const QSize& rendererSize,
                    QStringList* errors = nullptr);
    void release();

    bool isValid() const { return m_initialized; }
    const EffectDesc& desc() const { return m_desc; }
    const EffectOption& option() const { return m_option; }

    //! 绑定本效果的输入纹理（不拷贝，直接引用调用方的纹理）。
    void bindInput(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture, const QSize& inputSize);
    //! memoryBarrier=false 时由调用方在 EndQuery 之后自行插入屏障（计时更准确）。
    bool dispatchPass(QOpenGLFunctions_4_3_Core* gl, int passIndex, bool memoryBarrier = true);
    void draw(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture, const QSize& inputSize);

    unsigned int outputTexture() const { return m_outputTexture; }
    QSize outputSize() const { return m_outputSize; }
    QSize inputSize() const { return m_inputSize; }
    int passCount() const { return m_passes.size(); }

    //! 按配方规则计算 OUTPUT 尺寸（OUTPUT 自带尺寸时以表达式为准）。
    static QSize computeOutputSize(const EffectDesc& desc, const EffectOption& option,
                                   const QSize& inputSize, const QSize& rendererSize,
                                   QString* error = nullptr);

private:
    struct TextureSlot {
        QString name;
        unsigned int texture = 0;
        QSize size;
        bool isInput = false;
        bool owned = false;
        unsigned int glFormat = 0;
    };

    struct InputBinding {
        int unit = 0;
        unsigned int texture = 0;
        unsigned int sampler = 0;
        bool isInput = false;
    };

    struct OutputBinding {
        int binding = 0;
        unsigned int texture = 0;
        unsigned int glFormat = 0;
    };

    struct UniformSlot {
        int location = -1;
        bool isInt = false;
        double value = 0.0;
    };

    struct PassRuntime {
        unsigned int program = 0;
        int inputSizeLocation = -1;
        int outputSizeLocation = -1;
        int inputPtLocation = -1;
        int outputPtLocation = -1;
        int scaleLocation = -1;
        QVector<InputBinding> inputs;
        QVector<int> samplerLocations;
        QVector<OutputBinding> outputs;
        QVector<UniformSlot> params;
        QSize inSize;
        QSize outSize;
        int groupsX = 1;
        int groupsY = 1;
    };

    TextureSlot* slot(const QString& name);
    const TextureSlot* slot(const QString& name) const;
    bool createTexture(const QString& name, const QSize& size, const QString& format, bool uploadFromFile);

    QOpenGLFunctions_4_3_Core* m_gl = nullptr;
    EffectDesc m_desc;
    EffectOption m_option;
    QSize m_inputSize;
    QSize m_outputSize;
    unsigned int m_outputTexture = 0;
    QVector<TextureSlot> m_textures;
    QVector<PassRuntime> m_passes;
    QVector<unsigned int> m_samplers;
    bool m_initialized = false;
};

} // namespace magpiefx
