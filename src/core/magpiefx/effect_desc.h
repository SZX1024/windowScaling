#pragma once

#include <QHash>
#include <QSize>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

namespace magpiefx {

//! 参数（对应 //!PARAMETER 块）。布尔 = int + MIN 0 / MAX 1 / STEP 1。
struct EffectParameter {
    QString label;
    QString name;
    bool isInt = false;
    double def = 0.0;
    double min = 0.0;
    double max = 0.0;
    double step = 0.0;
};

//! 纹理（对应 //!TEXTURE 块）。INPUT/OUTPUT 按名字识别。
struct EffectTexture {
    QString name;
    bool isInput = false;
    bool isOutput = false;
    bool hasSize = false;
    QString widthExpr;
    QString heightExpr;
    QString format;
    QString sourceFile;
};

//! 采样状态（对应 //!SAMPLER 块）。本方言用 //!TEXTURE 绑定到具体纹理。
struct EffectSampler {
    QString name;
    QString filter = QStringLiteral("LINEAR");
    QString address = QStringLiteral("CLAMP");
    QString texture;
};

//! 通道（对应 //!PASS 块）。bodyLine 用于把编译错误映射回源文件行号。
struct EffectPass {
    int index = 0;
    QString desc;
    QString style = QStringLiteral("CS");
    QStringList in;
    QStringList out;
    int blockX = 0;
    int blockY = 0;
    int threadsX = 1;
    int threadsY = 1;
    int threadsZ = 1;
    QString body;
    QString entryName;
    int bodyLine = 0;
};

//! 一个效果文件的完整描述。
struct EffectDesc {
    QString name;
    QString sortName;
    QVector<EffectParameter> params;
    QVector<EffectTexture> textures;
    QVector<EffectSampler> samplers;
    QVector<EffectPass> passes;
    QString common;
    int commonLine = 0;
    QString sourcePath;
    QString sourceHash;
    bool canScale = true;
    bool fp16 = false;

    const EffectTexture* texture(const QString& textureName) const
    {
        for (const EffectTexture& t : textures) {
            if (t.name == textureName) {
                return &t;
            }
        }
        return nullptr;
    }

    const EffectParameter* parameter(const QString& parameterName) const
    {
        for (const EffectParameter& p : params) {
            if (p.name == parameterName) {
                return &p;
            }
        }
        return nullptr;
    }

    const EffectSampler* samplerForTexture(const QString& textureName) const
    {
        for (const EffectSampler& s : samplers) {
            if (s.texture == textureName) {
                return &s;
            }
        }
        return nullptr;
    }
};

//! 配方层缩放类型（不属于效果文件）。
enum class ScalingType {
    Normal,
    Fit,
    Absolute,
    Fill,
};

inline QString scalingTypeName(ScalingType type)
{
    switch (type) {
    case ScalingType::Normal:
        return QStringLiteral("Normal");
    case ScalingType::Fit:
        return QStringLiteral("Fit");
    case ScalingType::Absolute:
        return QStringLiteral("Absolute");
    case ScalingType::Fill:
        return QStringLiteral("Fill");
    }
    return QStringLiteral("Normal");
}

inline bool scalingTypeFromName(const QString& name, ScalingType* out)
{
    const QString lower = name.trimmed().toLower();
    if (lower == QLatin1String("normal")) {
        *out = ScalingType::Normal;
        return true;
    }
    if (lower == QLatin1String("fit")) {
        *out = ScalingType::Fit;
        return true;
    }
    if (lower == QLatin1String("absolute")) {
        *out = ScalingType::Absolute;
        return true;
    }
    if (lower == QLatin1String("fill")) {
        *out = ScalingType::Fill;
        return true;
    }
    return false;
}

//! 配方层的一个效果实例（不属于效果文件）。
struct EffectOption {
    QString name;
    QHash<QString, double> parameters;
    ScalingType scalingType = ScalingType::Normal;
    QSizeF scale = QSizeF(1.0, 1.0);

    double parameter(const QString& parameterName, double fallback) const
    {
        const auto it = parameters.constFind(parameterName);
        return it == parameters.constEnd() ? fallback : it.value();
    }
};

//! OUTPUT 缺省内部格式：R8G8B8A8_UNORM（效果可用 //!FORMAT 覆盖）。
inline QString defaultOutputFormat()
{
    return QStringLiteral("R8G8B8A8_UNORM");
}

//! 纹理实际使用的格式（OUTPUT 缺省 rgba8，中间纹理必须显式声明）。
inline QString effectiveFormat(const EffectTexture& texture)
{
    if (!texture.format.isEmpty()) {
        return texture.format;
    }
    if (texture.isOutput) {
        return defaultOutputFormat();
    }
    return QString();
}

inline bool isSupportedFormat(const QString& format)
{
    static const QStringList formats = {
        QStringLiteral("R8_UNORM"),
        QStringLiteral("R8G8_UNORM"),
        QStringLiteral("R8G8B8A8_UNORM"),
        QStringLiteral("R16_FLOAT"),
        QStringLiteral("R16G16_FLOAT"),
        QStringLiteral("R16G16B16A16_FLOAT"),
        QStringLiteral("R32_FLOAT"),
        QStringLiteral("R32G32_FLOAT"),
    };
    return formats.contains(format);
}

//! GLSL image 格式限定符（imageStore 必须与实际内部格式匹配）。
inline QString imageFormatQualifier(const QString& format)
{
    if (format == QLatin1String("R8_UNORM")) {
        return QStringLiteral("r8");
    }
    if (format == QLatin1String("R8G8_UNORM")) {
        return QStringLiteral("rg8");
    }
    if (format == QLatin1String("R8G8B8A8_UNORM")) {
        return QStringLiteral("rgba8");
    }
    if (format == QLatin1String("R16_FLOAT")) {
        return QStringLiteral("r16f");
    }
    if (format == QLatin1String("R16G16_FLOAT")) {
        return QStringLiteral("rg16f");
    }
    if (format == QLatin1String("R16G16B16A16_FLOAT")) {
        return QStringLiteral("rgba16f");
    }
    if (format == QLatin1String("R32_FLOAT")) {
        return QStringLiteral("r32f");
    }
    if (format == QLatin1String("R32G32_FLOAT")) {
        return QStringLiteral("rg32f");
    }
    return QString();
}

} // namespace magpiefx
