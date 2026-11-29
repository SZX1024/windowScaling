#include "effect_drawer.h"

#include "expr.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QImage>
#include <QOpenGLFunctions_4_3_Core>

#include <cmath>
#include <cstring>

namespace magpiefx {
namespace {

struct FormatEntry {
    const char* name;
    unsigned int internal;
};

const FormatEntry kFormats[] = {
    {"R8_UNORM", GL_R8},
    {"R8G8_UNORM", GL_RG8},
    {"R8G8B8A8_UNORM", GL_RGBA8},
    {"R16_FLOAT", GL_R16F},
    {"R16G16_FLOAT", GL_RG16F},
    {"R16G16B16A16_FLOAT", GL_RGBA16F},
    {"R32_FLOAT", GL_R32F},
    {"R32G32_FLOAT", GL_RG32F},
};

unsigned int glFormatFromName(const QString& format)
{
    for (const FormatEntry& entry : kFormats) {
        if (format == QLatin1String(entry.name)) {
            return entry.internal;
        }
    }
    return GL_RGBA8;
}

int roundToInt(double value)
{
    return static_cast<int>(std::lround(value));
}

QSize sanitizedSize(double width, double height)
{
    const int w = qMax(1, roundToInt(width));
    const int h = qMax(1, roundToInt(height));
    return QSize(w, h);
}

struct DdsData {
    QSize size;
    unsigned int internalFormat = 0;
    unsigned int uploadFormat = 0;
    unsigned int uploadType = 0;
    QByteArray pixels;
};

quint32 readU32LE(const char* p)
{
    quint32 v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

bool loadDdsFile(const QString& path, DdsData* out, bool headerOnly = false)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray raw = headerOnly ? file.read(148) : file.readAll();
    if (raw.size() < 128 || std::memcmp(raw.constData(), "DDS ", 4) != 0) {
        return false;
    }
    const char* data = raw.constData();
    const quint32 headerSize = readU32LE(data + 4);
    if (headerSize != 124) {
        return false;
    }
    const quint32 height = readU32LE(data + 12);
    const quint32 width = readU32LE(data + 16);
    if (width == 0 || height == 0) {
        return false;
    }
    const quint32 fourcc = readU32LE(data + 84);
    const quint32 bpp = readU32LE(data + 88);
    const quint32 rMask = readU32LE(data + 92);
    const quint32 gMask = readU32LE(data + 96);

    int offset = 128;
    int bytesPerPixel = 0;
    DdsData dds;
    dds.size = QSize(static_cast<int>(width), static_cast<int>(height));

    if (fourcc == 0x30315844u) { // "DX10"
        if (raw.size() < 148) {
            return false;
        }
        offset = 148;
        const quint32 dxgi = readU32LE(data + 128);
        switch (dxgi) {
        case 10: // R16G16B16A16_FLOAT
            dds.internalFormat = GL_RGBA16F;
            dds.uploadFormat = GL_RGBA;
            dds.uploadType = GL_HALF_FLOAT;
            bytesPerPixel = 8;
            break;
        case 28: // R8G8B8A8_UNORM
            dds.internalFormat = GL_RGBA8;
            dds.uploadFormat = GL_RGBA;
            dds.uploadType = GL_UNSIGNED_BYTE;
            bytesPerPixel = 4;
            break;
        case 87: // B8G8R8A8_UNORM
            dds.internalFormat = GL_RGBA8;
            dds.uploadFormat = GL_BGRA;
            dds.uploadType = GL_UNSIGNED_BYTE;
            bytesPerPixel = 4;
            break;
        case 49: // R8G8_UNORM
            dds.internalFormat = GL_RG8;
            dds.uploadFormat = GL_RG;
            dds.uploadType = GL_UNSIGNED_BYTE;
            bytesPerPixel = 2;
            break;
        case 61: // R8_UNORM
            dds.internalFormat = GL_R8;
            dds.uploadFormat = GL_RED;
            dds.uploadType = GL_UNSIGNED_BYTE;
            bytesPerPixel = 1;
            break;
        default:
            return false;
        }
    } else if (fourcc == 113u) { // D3DFMT_A16B16G16R16F
        dds.internalFormat = GL_RGBA16F;
        dds.uploadFormat = GL_RGBA;
        dds.uploadType = GL_HALF_FLOAT;
        bytesPerPixel = 8;
    } else if (fourcc == 0u && bpp == 32) {
        dds.internalFormat = GL_RGBA8;
        dds.uploadFormat = (rMask == 0x00ff0000u) ? GL_BGRA : GL_RGBA;
        dds.uploadType = GL_UNSIGNED_BYTE;
        bytesPerPixel = 4;
    } else if (fourcc == 0u && bpp == 16 && rMask == 0xffu && gMask == 0xff00u) {
        dds.internalFormat = GL_RG8;
        dds.uploadFormat = GL_RG;
        dds.uploadType = GL_UNSIGNED_BYTE;
        bytesPerPixel = 2;
    } else if (fourcc == 0u && bpp == 8) {
        dds.internalFormat = GL_R8;
        dds.uploadFormat = GL_RED;
        dds.uploadType = GL_UNSIGNED_BYTE;
        bytesPerPixel = 1;
    } else {
        return false;
    }

    if (!headerOnly) {
        const qint64 expectedBytes = static_cast<qint64>(width) * static_cast<qint64>(height)
                                     * static_cast<qint64>(bytesPerPixel);
        if (raw.size() < offset + expectedBytes) {
            return false;
        }
        dds.pixels = raw.mid(offset, static_cast<int>(expectedBytes));
    }
    if (out) {
        *out = dds;
    }
    return true;
}

} // namespace

EffectDrawer::EffectDrawer() = default;

EffectDrawer::~EffectDrawer()
{
    // 不能在任意上下文里删 GL 对象；release() 必须在上下文当前时显式调用。
    m_initialized = false;
}

QSize EffectDrawer::computeOutputSize(const EffectDesc& desc, const EffectOption& option,
                                      const QSize& inputSize, const QSize& rendererSize,
                                      QString* error)
{
    const EffectTexture* output = desc.texture(QStringLiteral("OUTPUT"));
    if (!output) {
        if (error) {
            *error = QStringLiteral("%1: 缺少 OUTPUT 纹理声明").arg(desc.name);
        }
        return QSize();
    }
    if (inputSize.width() <= 0 || inputSize.height() <= 0) {
        if (error) {
            *error = QStringLiteral("%1: 输入尺寸无效").arg(desc.name);
        }
        return QSize();
    }

    if (output->hasSize) {
        ExprContext context;
        context.inputWidth = inputSize.width();
        context.inputHeight = inputSize.height();
        context.hasInput = true;
        context.hasOutput = false;

        const ExprResult width = evaluateExpr(output->widthExpr.toStdString(), context);
        if (!width.ok) {
            if (error) {
                *error = QStringLiteral("%1: OUTPUT 的 WIDTH 表达式求值失败：%2")
                             .arg(desc.name, QString::fromStdString(width.error));
            }
            return QSize();
        }
        const ExprResult height = evaluateExpr(output->heightExpr.toStdString(), context);
        if (!height.ok) {
            if (error) {
                *error = QStringLiteral("%1: OUTPUT 的 HEIGHT 表达式求值失败：%2")
                             .arg(desc.name, QString::fromStdString(height.error));
            }
            return QSize();
        }
        if (width.value < 1.0 || height.value < 1.0) {
            if (error) {
                *error = QStringLiteral("%1: OUTPUT 尺寸表达式结果必须 >= 1").arg(desc.name);
            }
            return QSize();
        }
        return sanitizedSize(width.value, height.value);
    }

    const double inputWidth = inputSize.width();
    const double inputHeight = inputSize.height();
    const double scaleX = option.scale.width();
    const double scaleY = option.scale.height();
    const bool hasRenderer = rendererSize.width() > 0 && rendererSize.height() > 0;

    switch (option.scalingType) {
    case ScalingType::Absolute:
        return sanitizedSize(scaleX, scaleY);
    case ScalingType::Fit: {
        if (!hasRenderer) {
            return sanitizedSize(inputWidth * scaleX, inputHeight * scaleY);
        }
        const double factor = qMin(rendererSize.width() / inputWidth, rendererSize.height() / inputHeight);
        return sanitizedSize(inputWidth * factor * scaleX, inputHeight * factor * scaleY);
    }
    case ScalingType::Fill:
        if (!hasRenderer) {
            return sanitizedSize(inputWidth * scaleX, inputHeight * scaleY);
        }
        return rendererSize;
    case ScalingType::Normal:
    default:
        return sanitizedSize(inputWidth * scaleX, inputHeight * scaleY);
    }
}

EffectDrawer::TextureSlot* EffectDrawer::slot(const QString& name)
{
    for (TextureSlot& texture : m_textures) {
        if (texture.name == name) {
            return &texture;
        }
    }
    return nullptr;
}

const EffectDrawer::TextureSlot* EffectDrawer::slot(const QString& name) const
{
    for (const TextureSlot& texture : m_textures) {
        if (texture.name == name) {
            return &texture;
        }
    }
    return nullptr;
}

bool EffectDrawer::createTexture(const QString& name, const QSize& size, const QString& format,
                                 bool uploadFromFile)
{
    TextureSlot* texture = slot(name);
    if (!texture) {
        return false;
    }
    if (size.width() <= 0 || size.height() <= 0) {
        return false;
    }

    unsigned int internal = glFormatFromName(format);
    if (uploadFromFile) {
        const EffectTexture* declared = m_desc.texture(name);
        QString path = declared ? declared->sourceFile : QString();
        if (QFileInfo(path).isRelative()) {
            path = QFileInfo(m_desc.sourcePath).absoluteDir().filePath(path);
        }
        if (path.endsWith(QLatin1String(".dds"), Qt::CaseInsensitive)) {
            DdsData dds;
            if (!loadDdsFile(path, &dds, false)) {
                return false;
            }
            if (format.isEmpty()) {
                internal = dds.internalFormat;
            }
            unsigned int id = 0;
            m_gl->glGenTextures(1, &id);
            m_gl->glBindTexture(GL_TEXTURE_2D, id);
            m_gl->glTexStorage2D(GL_TEXTURE_2D, 1, internal, dds.size.width(), dds.size.height());
            m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            m_gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, dds.size.width(), dds.size.height(),
                                  dds.uploadFormat, dds.uploadType, dds.pixels.constData());
            m_gl->glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            texture->texture = id;
            texture->size = dds.size;
            texture->owned = true;
            texture->glFormat = internal;
            return true;
        }
    }

    unsigned int id = 0;
    m_gl->glGenTextures(1, &id);
    m_gl->glBindTexture(GL_TEXTURE_2D, id);
    m_gl->glTexStorage2D(GL_TEXTURE_2D, 1, internal, size.width(), size.height());
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    m_gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

    if (uploadFromFile) {
        const EffectTexture* declared = m_desc.texture(name);
        QString path = declared ? declared->sourceFile : QString();
        if (QFileInfo(path).isRelative()) {
            path = QFileInfo(m_desc.sourcePath).absoluteDir().filePath(path);
        }
        QImage image(path);
        if (image.isNull()) {
            m_gl->glDeleteTextures(1, &id);
            return false;
        }
        if (image.size() != size) {
            image = image.scaled(size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        }
        image = image.convertToFormat(QImage::Format_RGBA8888);
        m_gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, size.width(), size.height(), GL_RGBA,
                              GL_UNSIGNED_BYTE, image.constBits());
    } else {
        // 纹理内容由通道写满；未写到的像素保持未定义（与 Magpie 一致，不做清零）
    }

    texture->texture = id;
    texture->size = size;
    texture->owned = true;
    texture->glFormat = internal;
    return true;
}

bool EffectDrawer::initialize(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc,
                              const EffectOption& option, const QSize& inputSize,
                              const QSize& rendererSize, QStringList* errors, bool inlineParams)
{
    QStringList localErrors;
    auto report = [&](const QString& message) {
        localErrors.append(message);
    };

    release();

    if (!gl) {
        report(QStringLiteral("%1: 没有 GL 上下文").arg(desc.name));
        if (errors) {
            *errors += localErrors;
        }
        return false;
    }
    if (inputSize.width() <= 0 || inputSize.height() <= 0) {
        report(QStringLiteral("%1: 输入尺寸无效（%2x%3）")
                   .arg(desc.name)
                   .arg(inputSize.width())
                   .arg(inputSize.height()));
        if (errors) {
            *errors += localErrors;
        }
        return false;
    }

    m_gl = gl;
    m_desc = desc;
    m_option = option;
    m_inputSize = inputSize;
    m_rendererSize = rendererSize;

    QString sizeError;
    m_outputSize = computeOutputSize(desc, option, inputSize, rendererSize, &sizeError);
    if (!sizeError.isEmpty()) {
        report(sizeError);
    }
    if (!m_outputSize.isValid()) {
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }

    // 1. 纹理
    if (!createTextures(&localErrors)) {
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }
    if (!localErrors.isEmpty()) {
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }

    const TextureSlot* output = slot(QStringLiteral("OUTPUT"));
    if (!output) {
        report(QStringLiteral("%1: 缺少 OUTPUT 纹理").arg(desc.name));
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }
    m_outputTexture = output->texture;

    // 2. 采样器对象
    for (const EffectSampler& sampler : desc.samplers) {
        unsigned int id = 0;
        gl->glGenSamplers(1, &id);
        const unsigned int filter = sampler.filter.compare(QLatin1String("POINT"), Qt::CaseInsensitive) == 0
                                        ? GL_NEAREST
                                        : GL_LINEAR;
        const unsigned int address = sampler.address.compare(QLatin1String("WRAP"), Qt::CaseInsensitive) == 0
                                         ? GL_REPEAT
                                         : GL_CLAMP_TO_EDGE;
        gl->glSamplerParameteri(id, GL_TEXTURE_MIN_FILTER, static_cast<int>(filter));
        gl->glSamplerParameteri(id, GL_TEXTURE_MAG_FILTER, static_cast<int>(filter));
        gl->glSamplerParameteri(id, GL_TEXTURE_WRAP_S, static_cast<int>(address));
        gl->glSamplerParameteri(id, GL_TEXTURE_WRAP_T, static_cast<int>(address));
        m_samplers.append(id);
    }

    // 3. 通道程序
    const CompiledEffect compiled = compileEffect(
        gl, desc, qgetenv("WSCALING_DUMP_SHADERS") == "1", inlineParams ? &option : nullptr);
    if (!compiled.errors.isEmpty()) {
        for (const CompileError& error : compiled.errors) {
            report(QStringLiteral("%1: 通道 %2 编译失败\n%3")
                       .arg(desc.name)
                       .arg(error.passIndex)
                       .arg(error.log));
        }
        if (errors) {
            *errors += localErrors;
        }
        CompiledEffect mutableCompiled = compiled;
        releasePrograms(gl, &mutableCompiled);
        release();
        return false;
    }

    m_fp16 = compiled.usedFp16Spirv;

    for (int i = 0; i < desc.passes.size(); ++i) {
        const EffectPass& pass = desc.passes.at(i);
        PassRuntime runtime;
        runtime.program = i < compiled.programs.size() ? compiled.programs.at(i) : 0;
        if (runtime.program == 0) {
            report(QStringLiteral("%1: 通道 %2 没有可用的 GL 程序").arg(desc.name).arg(pass.index));
            continue;
        }

        QHash<int, GLenum> spirvUniformTypes;
        if (m_fp16) {
            GLint activeCount = 0;
            gl->glGetProgramInterfaceiv(runtime.program, GL_UNIFORM, GL_ACTIVE_RESOURCES, &activeCount);
            const GLenum props[2] = {GL_LOCATION, GL_TYPE};
            for (int r = 0; r < activeCount; ++r) {
                GLint values[2] = {-1, 0};
                gl->glGetProgramResourceiv(runtime.program, GL_UNIFORM, static_cast<unsigned int>(r), 2,
                                           props, 2, nullptr, values);
                if (values[0] >= 0
                    && (values[1] == GL_UNSIGNED_INT_VEC2 || values[1] == GL_FLOAT_VEC2
                        || values[1] == GL_INT || values[1] == GL_FLOAT)) {
                    spirvUniformTypes.insert(values[0], static_cast<GLenum>(values[1]));
                }
            }
            runtime.inputSizeLocation =
                (spirvUniformTypes.value(0) == GL_UNSIGNED_INT_VEC2) ? 0 : -1;
            runtime.outputSizeLocation =
                (spirvUniformTypes.value(1) == GL_UNSIGNED_INT_VEC2) ? 1 : -1;
            runtime.inputPtLocation = (spirvUniformTypes.value(2) == GL_FLOAT_VEC2) ? 2 : -1;
            runtime.outputPtLocation = (spirvUniformTypes.value(3) == GL_FLOAT_VEC2) ? 3 : -1;
            runtime.scaleLocation = (spirvUniformTypes.value(4) == GL_FLOAT_VEC2) ? 4 : -1;
        } else {
            runtime.inputSizeLocation = gl->glGetUniformLocation(runtime.program, "uInputSize");
            runtime.outputSizeLocation = gl->glGetUniformLocation(runtime.program, "uOutputSize");
            runtime.inputPtLocation = gl->glGetUniformLocation(runtime.program, "uInputPt");
            runtime.outputPtLocation = gl->glGetUniformLocation(runtime.program, "uOutputPt");
            runtime.scaleLocation = gl->glGetUniformLocation(runtime.program, "uScale");
        }

        int unit = 0;
        for (const QString& name : pass.in) {
            const TextureSlot* input = slot(name);
            if (!input) {
                report(QStringLiteral("%1: 通道 %2 的输入纹理 %3 不存在")
                           .arg(desc.name)
                           .arg(pass.index)
                           .arg(name));
                continue;
            }
            InputBinding binding;
            binding.unit = unit++;
            binding.texture = input->texture;
            binding.isInput = input->isInput;
            const EffectSampler* sampler = desc.samplerForTexture(name);
            if (sampler) {
                int samplerIndex = -1;
                for (int s = 0; s < desc.samplers.size(); ++s) {
                    if (desc.samplers.at(s).name == sampler->name) {
                        samplerIndex = s;
                        break;
                    }
                }
                binding.sampler = samplerIndex >= 0 && samplerIndex < m_samplers.size()
                                      ? m_samplers.at(samplerIndex)
                                      : 0;
            }
            if (runtime.inSize.isEmpty()) {
                runtime.inSize = input->size;
            }
            runtime.inputs.append(binding);
            runtime.samplerLocations.append(
                m_fp16 ? -1
                       : gl->glGetUniformLocation(runtime.program, name.toUtf8().constData()));
        }

        int bindingIndex = 0;
        for (const QString& name : pass.out) {
            const TextureSlot* target = slot(name);
            if (!target) {
                report(QStringLiteral("%1: 通道 %2 的输出纹理 %3 不存在")
                           .arg(desc.name)
                           .arg(pass.index)
                           .arg(name));
                continue;
            }
            OutputBinding binding;
            binding.name = name;
            binding.binding = bindingIndex++;
            binding.texture = target->texture;
            binding.size = target->size;
            binding.glFormat = target->glFormat;
            if (runtime.outSize.isEmpty()) {
                runtime.outSize = target->size;
            }
            runtime.outputs.append(binding);
        }

        if (runtime.inSize.isEmpty()) {
            report(QStringLiteral("%1: 通道 %2 没有有效的输入尺寸").arg(desc.name).arg(pass.index));
        }
        if (runtime.outSize.isEmpty()) {
            report(QStringLiteral("%1: 通道 %2 没有有效的输出尺寸").arg(desc.name).arg(pass.index));
        }

        if (!inlineParams) {
            for (int pi = 0; pi < desc.params.size(); ++pi) {
                const EffectParameter& parameter = desc.params.at(pi);
                UniformSlot uniform;
                uniform.isInt = parameter.isInt;
                uniform.value = qBound(parameter.min,
                                       option.parameter(parameter.name, parameter.def),
                                       parameter.max);
                if (m_fp16) {
                    const int loc = 5 + pi;
                    const GLenum expected = parameter.isInt ? GL_INT : GL_FLOAT;
                    uniform.location = (spirvUniformTypes.value(loc) == expected) ? loc : -1;
                } else {
                    uniform.location =
                        gl->glGetUniformLocation(runtime.program, parameter.name.toUtf8().constData());
                }
                if (uniform.location >= 0) {
                    runtime.params.append(uniform);
                }
            }
        }

        runtime.groupsX = qMax(1, (runtime.outSize.width() + pass.blockX - 1) / qMax(1, pass.blockX));
        runtime.groupsY = qMax(1, (runtime.outSize.height() + pass.blockY - 1) / qMax(1, pass.blockY));

        m_passes.append(runtime);
    }

    if (!localErrors.isEmpty()) {
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }

    m_initialized = true;
    m_gl->glUseProgram(0);
    m_gl->glBindTexture(GL_TEXTURE_2D, 0);
    return true;
}

void EffectDrawer::release()
{
    if (m_gl) {
        for (TextureSlot& texture : m_textures) {
            if (texture.owned && texture.texture != 0) {
                m_gl->glDeleteTextures(1, &texture.texture);
            }
            texture.texture = 0;
            texture.owned = false;
        }
        for (unsigned int sampler : m_samplers) {
            if (sampler != 0) {
                m_gl->glDeleteSamplers(1, &sampler);
            }
        }
        for (PassRuntime& pass : m_passes) {
            if (pass.program != 0) {
                m_gl->glDeleteProgram(pass.program);
                pass.program = 0;
            }
        }
    }
    m_textures.clear();
    m_samplers.clear();
    m_passes.clear();
    m_outputTexture = 0;
    m_outputSize = QSize();
    m_inputSize = QSize();
    m_rendererSize = QSize();
    m_initialized = false;
    m_fp16 = false;
}

void EffectDrawer::destroyOwnedTextures()
{
    if (!m_gl) {
        return;
    }
    for (TextureSlot& texture : m_textures) {
        if (texture.owned && texture.texture != 0) {
            m_gl->glDeleteTextures(1, &texture.texture);
        }
        texture.texture = 0;
        texture.owned = false;
    }
}

bool EffectDrawer::createTextures(QStringList* localErrors)
{
    destroyOwnedTextures();
    m_textures.clear();
    m_outputTexture = 0;

    const QString name = m_desc.name;
    for (const EffectTexture& texture : m_desc.textures) {
        TextureSlot slotEntry;
        slotEntry.name = texture.name;
        slotEntry.isInput = texture.isInput;
        slotEntry.glFormat = glFormatFromName(effectiveFormat(texture));
        if (texture.isInput) {
            slotEntry.texture = 0; // 调用方的纹理，本对象不拥有
            slotEntry.owned = false;
            slotEntry.size = m_inputSize;
            m_textures.append(slotEntry);
            continue;
        }

        QSize size = m_outputSize;
        if (texture.hasSize) {
            ExprContext context;
            context.inputWidth = m_inputSize.width();
            context.inputHeight = m_inputSize.height();
            context.outputWidth = m_outputSize.width();
            context.outputHeight = m_outputSize.height();
            context.hasInput = true;
            context.hasOutput = true;

            const ExprResult width = evaluateExpr(texture.widthExpr.toStdString(), context);
            const ExprResult height = evaluateExpr(texture.heightExpr.toStdString(), context);
            if (!width.ok || !height.ok) {
                if (localErrors) {
                    localErrors->append(QStringLiteral("%1: 纹理 %2 的尺寸表达式求值失败（%3）")
                                            .arg(name, texture.name,
                                                 QString::fromStdString(width.ok ? height.error
                                                                                : width.error)));
                }
                continue;
            }
            if (width.value < 1.0 || height.value < 1.0) {
                if (localErrors) {
                    localErrors->append(QStringLiteral("%1: 纹理 %2 的尺寸必须 >= 1")
                                            .arg(name, texture.name));
                }
                continue;
            }
            size = sanitizedSize(width.value, height.value);
        } else if (!texture.sourceFile.isEmpty()) {
            size = QSize();
        }

        m_textures.append(slotEntry);
        // 文件纹理的尺寸可能来自图片本身
        if (!texture.sourceFile.isEmpty() && !texture.hasSize) {
            QString path = texture.sourceFile;
            if (QFileInfo(path).isRelative()) {
                path = QFileInfo(m_desc.sourcePath).absoluteDir().filePath(path);
            }
            if (path.endsWith(QLatin1String(".dds"), Qt::CaseInsensitive)) {
                DdsData dds;
                if (!loadDdsFile(path, &dds, true)) {
                    if (localErrors) {
                        localErrors->append(QStringLiteral("%1: 无法加载 //!SOURCE %2")
                                                .arg(name, texture.sourceFile));
                    }
                    continue;
                }
                size = dds.size;
            } else {
                const QImage image(path);
                if (image.isNull()) {
                    if (localErrors) {
                        localErrors->append(QStringLiteral("%1: 无法加载 //!SOURCE %2")
                                                .arg(name, texture.sourceFile));
                    }
                    continue;
                }
                size = image.size();
            }
        }
        if (!createTexture(texture.name, size, effectiveFormat(texture),
                           !texture.sourceFile.isEmpty())) {
            if (localErrors) {
                localErrors->append(QStringLiteral("%1: 无法创建纹理 %2（%3x%4）")
                                        .arg(name, texture.name)
                                        .arg(size.width())
                                        .arg(size.height()));
            }
        }
    }

    const TextureSlot* output = slot(QStringLiteral("OUTPUT"));
    if (!output || output->texture == 0) {
        if (localErrors) {
            localErrors->append(QStringLiteral("%1: 缺少 OUTPUT 纹理").arg(name));
        }
        return false;
    }
    return localErrors ? localErrors->isEmpty() : true;
}

void EffectDrawer::rebindPassTextures()
{
    for (int i = 0; i < m_passes.size() && i < m_desc.passes.size(); ++i) {
        PassRuntime& runtime = m_passes[i];
        const EffectPass& pass = m_desc.passes.at(i);

        QSize inSize;
        for (int j = 0; j < pass.in.size() && j < runtime.inputs.size(); ++j) {
            const TextureSlot* input = slot(pass.in.at(j));
            if (!input) {
                continue;
            }
            runtime.inputs[j].texture = input->texture;
            runtime.inputs[j].isInput = input->isInput;
            if (inSize.isEmpty()) {
                inSize = input->size;
            }
        }

        QSize outSize;
        for (int j = 0; j < pass.out.size() && j < runtime.outputs.size(); ++j) {
            const TextureSlot* target = slot(pass.out.at(j));
            if (!target) {
                continue;
            }
            runtime.outputs[j].texture = target->texture;
            runtime.outputs[j].size = target->size;
            runtime.outputs[j].glFormat = target->glFormat;
            if (outSize.isEmpty()) {
                outSize = target->size;
            }
        }

        if (!inSize.isEmpty()) {
            runtime.inSize = inSize;
        }
        if (!outSize.isEmpty()) {
            runtime.outSize = outSize;
        }
        runtime.groupsX = qMax(1, (runtime.outSize.width() + pass.blockX - 1) / qMax(1, pass.blockX));
        runtime.groupsY = qMax(1, (runtime.outSize.height() + pass.blockY - 1) / qMax(1, pass.blockY));
    }
}

bool EffectDrawer::resize(QOpenGLFunctions_4_3_Core* gl, const QSize& inputSize,
                          const QSize& rendererSize, QStringList* errors)
{
    QStringList localErrors;
    auto report = [&](const QString& message) { localErrors.append(message); };

    if (!gl || !m_initialized) {
        report(QStringLiteral("%1: 无法就地重建（未初始化或没有 GL 上下文）").arg(m_desc.name));
        if (errors) {
            *errors += localErrors;
        }
        return false;
    }
    if (inputSize == m_inputSize && rendererSize == m_rendererSize) {
        return true;
    }
    if (inputSize.width() <= 0 || inputSize.height() <= 0) {
        report(QStringLiteral("%1: 输入尺寸无效（%2x%3）")
                   .arg(m_desc.name)
                   .arg(inputSize.width())
                   .arg(inputSize.height()));
        if (errors) {
            *errors += localErrors;
        }
        return false;
    }

    QString sizeError;
    const QSize outputSize = computeOutputSize(m_desc, m_option, inputSize, rendererSize, &sizeError);
    if (!sizeError.isEmpty() || !outputSize.isValid()) {
        report(sizeError.isEmpty()
                   ? QStringLiteral("%1: 输出尺寸无效").arg(m_desc.name)
                   : sizeError);
        if (errors) {
            *errors += localErrors;
        }
        return false;
    }

    m_inputSize = inputSize;
    m_outputSize = outputSize;
    m_rendererSize = rendererSize;
    // program 全部复用：只重建纹理（尺寸变了、格式与通道绑定关系不变）。
    if (!createTextures(&localErrors)) {
        if (errors) {
            *errors += localErrors;
        }
        release();
        return false;
    }
    m_outputTexture = slot(QStringLiteral("OUTPUT"))->texture;
    rebindPassTextures();
    return true;
}

void EffectDrawer::bindInput(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture,
                             const QSize& inputSize)
{
    Q_UNUSED(gl);
    TextureSlot* input = slot(QStringLiteral("INPUT"));
    if (!input) {
        return;
    }
    input->texture = inputTexture;
    if (inputSize.isValid()) {
        input->size = inputSize;
        m_inputSize = inputSize;
    }
    for (PassRuntime& pass : m_passes) {
        for (InputBinding& binding : pass.inputs) {
            if (binding.isInput) {
                binding.texture = inputTexture;
            }
        }
        if (pass.inputs.isEmpty()) {
            continue;
        }
        if (pass.inputs.first().isInput) {
            pass.inSize = input->size;
        }
    }
    // 输入尺寸变化时更新调度组数
    for (int i = 0; i < m_passes.size(); ++i) {
        const EffectPass& pass = m_desc.passes.at(i);
        m_passes[i].groupsX = qMax(1, (m_passes[i].outSize.width() + pass.blockX - 1) / qMax(1, pass.blockX));
        m_passes[i].groupsY = qMax(1, (m_passes[i].outSize.height() + pass.blockY - 1) / qMax(1, pass.blockY));
    }
}

bool EffectDrawer::dispatchPass(QOpenGLFunctions_4_3_Core* gl, int passIndex, bool memoryBarrier)
{
    if (!m_initialized || passIndex < 0 || passIndex >= m_passes.size()) {
        return false;
    }
    PassRuntime& runtime = m_passes[passIndex];
    if (runtime.program == 0) {
        return false;
    }

    gl->glUseProgram(runtime.program);

    for (const OutputBinding& binding : runtime.outputs) {
        gl->glBindImageTexture(static_cast<unsigned int>(binding.binding), binding.texture, 0, GL_FALSE, 0,
                               GL_WRITE_ONLY, binding.glFormat);
    }

    for (const InputBinding& binding : runtime.inputs) {
        gl->glActiveTexture(GL_TEXTURE0 + static_cast<unsigned int>(binding.unit));
        gl->glBindTexture(GL_TEXTURE_2D, binding.texture);
        gl->glBindSampler(static_cast<unsigned int>(binding.unit), binding.sampler);
    }

    // 采样器 uniform 需要显式绑定纹理单元（位置在 initialize 时缓存）
    for (int i = 0; i < runtime.samplerLocations.size(); ++i) {
        if (runtime.samplerLocations.at(i) >= 0) {
            gl->glUniform1i(runtime.samplerLocations.at(i), runtime.inputs.at(i).unit);
        }
    }

    if (runtime.inputSizeLocation >= 0) {
        gl->glUniform2ui(runtime.inputSizeLocation, static_cast<unsigned int>(runtime.inSize.width()),
                         static_cast<unsigned int>(runtime.inSize.height()));
    }
    if (runtime.outputSizeLocation >= 0) {
        gl->glUniform2ui(runtime.outputSizeLocation, static_cast<unsigned int>(runtime.outSize.width()),
                         static_cast<unsigned int>(runtime.outSize.height()));
    }
    if (runtime.inputPtLocation >= 0) {
        gl->glUniform2f(runtime.inputPtLocation, 1.0f / qMax(1, runtime.inSize.width()),
                        1.0f / qMax(1, runtime.inSize.height()));
    }
    if (runtime.outputPtLocation >= 0) {
        gl->glUniform2f(runtime.outputPtLocation, 1.0f / qMax(1, runtime.outSize.width()),
                        1.0f / qMax(1, runtime.outSize.height()));
    }
    if (runtime.scaleLocation >= 0) {
        gl->glUniform2f(runtime.scaleLocation,
                        static_cast<float>(runtime.outSize.width()) / qMax(1, runtime.inSize.width()),
                        static_cast<float>(runtime.outSize.height()) / qMax(1, runtime.inSize.height()));
    }

    for (const UniformSlot& uniform : runtime.params) {
        if (uniform.isInt) {
            gl->glUniform1i(uniform.location, static_cast<int>(qRound(uniform.value)));
        } else {
            gl->glUniform1f(uniform.location, static_cast<float>(uniform.value));
        }
    }

    gl->glDispatchCompute(static_cast<unsigned int>(runtime.groupsX),
                          static_cast<unsigned int>(runtime.groupsY), 1);
    if (memoryBarrier) {
        gl->glMemoryBarrier(GL_SHADER_IMAGE_ACCESS_BARRIER_BIT | GL_TEXTURE_FETCH_BARRIER_BIT);
    }

    // 复位绑定，避免影响下一个效果
    for (const InputBinding& binding : runtime.inputs) {
        gl->glBindSampler(static_cast<unsigned int>(binding.unit), 0);
        gl->glActiveTexture(GL_TEXTURE0 + static_cast<unsigned int>(binding.unit));
        gl->glBindTexture(GL_TEXTURE_2D, 0);
    }
    gl->glActiveTexture(GL_TEXTURE0);
    return true;
}

QVector<EffectDrawer::PassTarget> EffectDrawer::passOutputTargets(int passIndex) const
{
    QVector<PassTarget> out;
    if (passIndex < 0 || passIndex >= m_passes.size()) {
        return out;
    }
    const PassRuntime& runtime = m_passes.at(passIndex);
    for (const OutputBinding& b : runtime.outputs) {
        PassTarget t;
        t.name = b.name;
        t.texture = b.texture;
        t.size = b.size;
        out.append(t);
    }
    return out;
}

void EffectDrawer::draw(QOpenGLFunctions_4_3_Core* gl, unsigned int inputTexture,
                        const QSize& inputSize)
{
    if (!m_initialized) {
        return;
    }
    bindInput(gl, inputTexture, inputSize);
    for (int i = 0; i < m_passes.size(); ++i) {
        dispatchPass(gl, i);
    }
    gl->glUseProgram(0);
}

} // namespace magpiefx