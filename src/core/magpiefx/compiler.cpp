#include "compiler.h"

#include "shader_cache.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QOpenGLContext>
#include <QOpenGLFunctions_4_3_Core>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QTemporaryDir>
#include <QTextStream>
#include <QThread>

#include <algorithm>
#include <cstdio>
#include <memory>
#include <vector>

namespace magpiefx {
namespace {

struct GeneratedSource {
    QStringList lines;
    QVector<int> fileLines;

    void add(const QString& line, int fileLine = 0)
    {
        lines.append(line);
        fileLines.append(fileLine);
    }

    void addMapped(const QString& text, int fileLine)
    {
        const QStringList split = text.split(QLatin1Char('\n'));
        for (const QString& line : split) {
            add(line, fileLine);
        }
    }
};

QString formatForTexture(const EffectTexture& texture)
{
    const QString format = effectiveFormat(texture);
    return format.isEmpty() ? defaultOutputFormat() : format;
}

QString entryName(const EffectPass& pass)
{
    if (!pass.entryName.isEmpty()) {
        return pass.entryName;
    }
    return QStringLiteral("Pass%1").arg(pass.index);
}

QString parameterType(const EffectParameter& parameter)
{
    return parameter.isInt ? QStringLiteral("int") : QStringLiteral("float");
}

QString fileNameOf(const QString& path)
{
    const QString name = QFileInfo(path).fileName();
    return name.isEmpty() ? path : name;
}

QString sanitized(const QString& name)
{
    QString result = name;
    result.replace(QLatin1Char('/'), QLatin1Char('_'));
    result.replace(QLatin1Char('\\'), QLatin1Char('_'));
    result.replace(QLatin1Char(' '), QLatin1Char('_'));
    return result.isEmpty() ? QStringLiteral("effect") : result;
}

QString shaderLog(QOpenGLFunctions_4_3_Core* gl, unsigned int shader)
{
    GLint length = 0;
    gl->glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) {
        return QString();
    }
    QByteArray buffer(static_cast<int>(length), '\0');
    GLsizei written = 0;
    gl->glGetShaderInfoLog(shader, length, &written, buffer.data());
    return QString::fromUtf8(buffer.constData(), static_cast<int>(written));
}

QString programLog(QOpenGLFunctions_4_3_Core* gl, unsigned int program)
{
    GLint length = 0;
    gl->glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
    if (length <= 1) {
        return QString();
    }
    QByteArray buffer(static_cast<int>(length), '\0');
    GLsizei written = 0;
    gl->glGetProgramInfoLog(program, length, &written, buffer.data());
    return QString::fromUtf8(buffer.constData(), static_cast<int>(written));
}

QString describeMapping(const EffectDesc& desc, const QVector<int>& generatedToFileLine,
                        const QString& log, QVector<int>* logLines)
{
    static const QRegularExpression mesaPattern(QStringLiteral("\\b0:(\\d+)\\("));
    static const QRegularExpression nvidiaPattern(QStringLiteral("\\b0\\((\\d+)\\)"));

    QSet<int> collected;
    for (const QRegularExpression& pattern : {mesaPattern, nvidiaPattern}) {
        auto it = pattern.globalMatch(log);
        while (it.hasNext()) {
            const QRegularExpressionMatch match = it.next();
            bool ok = false;
            const int line = match.captured(1).toInt(&ok);
            if (ok && line > 0) {
                collected.insert(line);
            }
        }
    }

    QVector<int> sorted;
    for (int line : collected) {
        sorted.append(line);
    }
    std::sort(sorted.begin(), sorted.end());
    if (logLines) {
        *logLines = sorted;
    }

    QStringList parts;
    for (int line : sorted) {
        if (line - 1 < generatedToFileLine.size() && generatedToFileLine.at(line - 1) > 0) {
            parts.append(QStringLiteral("  生成源码第 %1 行  <-  %2:%3")
                             .arg(line)
                             .arg(fileNameOf(desc.sourcePath))
                             .arg(generatedToFileLine.at(line - 1)));
        } else {
            parts.append(QStringLiteral("  生成源码第 %1 行  <-  （引擎前言）").arg(line));
        }
    }
    if (parts.isEmpty()) {
        return QString();
    }
    return QStringLiteral("--- 生成源码行号映射 ---\n") + parts.join(QLatin1Char('\n'));
}

void dumpSource(const EffectDesc& desc, int passIndex, const QString& source)
{
    QDir dir(QStringLiteral("/tmp/wsfx"));
    if (!dir.exists() && !dir.mkpath(QStringLiteral("."))) {
        return;
    }
    const QString base = QStringLiteral("%1/%2.pass%3")
                             .arg(dir.absolutePath(), sanitized(desc.name.isEmpty()
                                                                   ? fileNameOf(desc.sourcePath)
                                                                   : desc.name))
                             .arg(passIndex);
    QFile file(base + QStringLiteral(".comp"));
    if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        file.write(source.toUtf8());
    }
}

} // namespace

QString generatePassSource(const EffectDesc& desc, int passIndex,
                           QVector<int>* generatedToFileLine,
                           const EffectOption* inlineOption,
                           bool spirvFp16)
{
    if (passIndex < 0 || passIndex >= desc.passes.size()) {
        return QString();
    }

    const EffectPass& pass = desc.passes.at(passIndex);
    GeneratedSource source;

    // --- 引擎前言 ---
    if (spirvFp16) {
        source.add(QStringLiteral("#version 450 core"));
        source.add(QStringLiteral("#extension GL_EXT_shader_explicit_arithmetic_types_float16 : require"));
    } else {
        source.add(QStringLiteral("#version 430 core"));
    }
    source.add(QStringLiteral("layout(local_size_x = %1, local_size_y = %2, local_size_z = %3) in;")
                   .arg(pass.threadsX)
                   .arg(pass.threadsY)
                   .arg(pass.threadsZ));
    source.add(QString());
    if (spirvFp16) {
        source.add(QStringLiteral("#define MP_FP16 1"));
        source.add(QStringLiteral("#define MF float16_t"));
        source.add(QStringLiteral("#define MF1 float16_t"));
        source.add(QStringLiteral("#define MF2 f16vec2"));
        source.add(QStringLiteral("#define MF3 f16vec3"));
        source.add(QStringLiteral("#define MF4 f16vec4"));
        for (int r = 2; r <= 4; ++r) {
            for (int c = 2; c <= 4; ++c) {
                source.add(QStringLiteral("#define MP_MAT%1x%2 f16mat%1x%2").arg(r).arg(c));
            }
        }
    } else {
        source.add(QStringLiteral("#define MF1 float"));
        source.add(QStringLiteral("#define MF2 vec2"));
        source.add(QStringLiteral("#define MF3 vec3"));
        source.add(QStringLiteral("#define MF4 vec4"));
    }
    // 规格中的签名/示例使用 HLSL 风格向量名（uint2/uint3/float2），此处提供等价别名
    source.add(QStringLiteral("#define float2 vec2"));
    source.add(QStringLiteral("#define float3 vec3"));
    source.add(QStringLiteral("#define float4 vec4"));
    source.add(QStringLiteral("#define int2 ivec2"));
    source.add(QStringLiteral("#define int3 ivec3"));
    source.add(QStringLiteral("#define int4 ivec4"));
    source.add(QStringLiteral("#define uint2 uvec2"));
    source.add(QStringLiteral("#define uint3 uvec3"));
    source.add(QStringLiteral("#define uint4 uvec4"));
    source.add(QString());
    source.add(QStringLiteral("#define MP_BLOCK_WIDTH %1").arg(pass.blockX));
    source.add(QStringLiteral("#define MP_BLOCK_HEIGHT %1").arg(pass.blockY));
    source.add(QStringLiteral("#define MP_NUM_THREADS_X %1").arg(pass.threadsX));
    source.add(QStringLiteral("#define MP_NUM_THREADS_Y %1").arg(pass.threadsY));
    source.add(QStringLiteral("#define MP_NUM_THREADS_Z %1").arg(pass.threadsZ));
    source.add(QStringLiteral("#define MP_PS_STYLE %1")
                   .arg(pass.style == QLatin1String("PS") ? 1 : 0));
    source.add(QString());
    if (spirvFp16) {
        source.add(QStringLiteral("layout(location = 0) uniform uvec2 uInputSize;"));
        source.add(QStringLiteral("layout(location = 1) uniform uvec2 uOutputSize;"));
        source.add(QStringLiteral("layout(location = 2) uniform vec2 uInputPt;"));
        source.add(QStringLiteral("layout(location = 3) uniform vec2 uOutputPt;"));
        source.add(QStringLiteral("layout(location = 4) uniform vec2 uScale;"));
    } else {
        source.add(QStringLiteral("uniform uvec2 uInputSize;"));
        source.add(QStringLiteral("uniform uvec2 uOutputSize;"));
        source.add(QStringLiteral("uniform vec2 uInputPt;"));
        source.add(QStringLiteral("uniform vec2 uOutputPt;"));
        source.add(QStringLiteral("uniform vec2 uScale;"));
    }
    source.add(QString());
    source.add(QStringLiteral("uvec2 GetInputSize() { return uInputSize; }"));
    source.add(QStringLiteral("uvec2 GetOutputSize() { return uOutputSize; }"));
    source.add(QStringLiteral("vec2 GetInputPt() { return uInputPt; }"));
    source.add(QStringLiteral("vec2 GetOutputPt() { return uOutputPt; }"));
    source.add(QStringLiteral("vec2 GetScale() { return uScale; }"));
    source.add(QString());
    source.add(QStringLiteral("// 8x8 块内线性 id -> 二维偏移（缓存友好 swizzle）"));
    source.add(QStringLiteral("uvec2 Rmp8x8(uint id) { return uvec2(id & 7u, id >> 3u); }"));
    source.add(QString());

    // --- 参数（uniform 或内联 const 常量折叠）---
    if (!desc.params.isEmpty()) {
        source.add(inlineOption ? QStringLiteral("// 参数（编译期内联常量）")
                                : QStringLiteral("// 参数"));
        for (int pi = 0; pi < desc.params.size(); ++pi) {
            const EffectParameter& parameter = desc.params.at(pi);
            if (inlineOption) {
                const double clamped = qBound(
                    parameter.min, inlineOption->parameter(parameter.name, parameter.def),
                    parameter.max);
                if (parameter.isInt) {
                    source.add(QStringLiteral("const int %1 = %2;")
                                   .arg(parameter.name)
                                   .arg(qRound(clamped)));
                } else {
                    source.add(QStringLiteral("const float %1 = float(%2);")
                                   .arg(parameter.name, QString::number(clamped, 'g', 9)));
                }
            } else if (spirvFp16) {
                source.add(QStringLiteral("layout(location = %1) uniform %2 %3;")
                               .arg(5 + pi)
                               .arg(parameterType(parameter), parameter.name));
            } else {
                source.add(QStringLiteral("uniform %1 %2;")
                               .arg(parameterType(parameter), parameter.name));
            }
        }
        source.add(QString());
    }

    // --- COMMON ---
    if (!desc.common.trimmed().isEmpty()) {
        source.add(QStringLiteral("// 公共代码"));
        const QStringList commonLines = desc.common.split(QLatin1Char('\n'));
        for (int i = 0; i < commonLines.size(); ++i) {
            source.add(commonLines.at(i), desc.commonLine > 0 ? desc.commonLine + i : 0);
        }
        source.add(QString());
    }

    // --- 该通道的纹理/采样器声明 ---
    source.add(QStringLiteral("// 纹理"));
    int inputUnit = 0;
    for (const QString& name : pass.in) {
        if (spirvFp16) {
            source.add(QStringLiteral("layout(binding = %1) uniform sampler2D %2;")
                           .arg(inputUnit)
                           .arg(name));
        } else {
            source.add(QStringLiteral("uniform sampler2D %1;").arg(name));
        }
        ++inputUnit;
    }
    int binding = 0;
    for (const QString& name : pass.out) {
        const EffectTexture* texture = desc.texture(name);
        const QString format = texture ? formatForTexture(*texture) : defaultOutputFormat();
        source.add(QStringLiteral("layout(binding = %1, %2) uniform image2D %3;")
                       .arg(binding)
                       .arg(imageFormatQualifier(format), name));
        ++binding;
    }
    source.add(QString());

    // --- 通道正文 ---
    const QStringList bodyLines = pass.body.split(QLatin1Char('\n'));
    for (int i = 0; i < bodyLines.size(); ++i) {
        source.add(bodyLines.at(i), pass.bodyLine > 0 ? pass.bodyLine + i : 0);
    }
    source.add(QString());

    // --- 包装入口 ---
    source.add(QStringLiteral("void main()"));
    source.add(QStringLiteral("{"));
    if (pass.style == QLatin1String("PS")) {
        source.add(QStringLiteral("    uvec2 mpPixel = gl_GlobalInvocationID.xy;"));
        source.add(QStringLiteral("    if (any(greaterThanEqual(mpPixel, GetOutputSize()))) return;"));
        source.add(QStringLiteral("    vec2 mpPos = (vec2(mpPixel) + 0.5) * GetOutputPt();"));
        if (pass.out.size() > 1) {
            QStringList outVars;
            for (int oi = 0; oi < pass.out.size(); ++oi) {
                const QString var = QStringLiteral("mpOut%1").arg(oi);
                source.add(QStringLiteral("    MF4 %1 = MF4(0.0);").arg(var));
                outVars.append(var);
            }
            source.add(QStringLiteral("    %1(mpPos, %2);")
                           .arg(entryName(pass), outVars.join(QStringLiteral(", "))));
            for (int oi = 0; oi < pass.out.size(); ++oi) {
                const QString expr = spirvFp16 ? QStringLiteral("vec4(%1)").arg(outVars.at(oi))
                                               : outVars.at(oi);
                source.add(QStringLiteral("    imageStore(%1, ivec2(mpPixel), %2);")
                               .arg(pass.out.at(oi), expr));
            }
        } else {
            const QString outName = pass.out.isEmpty() ? QStringLiteral("OUTPUT") : pass.out.first();
            source.add(QStringLiteral("    MF4 mpColor = %1(mpPos);").arg(entryName(pass)));
            source.add(QStringLiteral("    imageStore(%1, ivec2(mpPixel), %2);")
                           .arg(outName, spirvFp16 ? QStringLiteral("vec4(mpColor)")
                                                   : QStringLiteral("mpColor")));
        }
    } else {
        source.add(QStringLiteral("    uvec2 mpGroupOrigin = gl_WorkGroupID.xy * uvec2(MP_BLOCK_WIDTH, MP_BLOCK_HEIGHT);"));
        source.add(QStringLiteral("    uvec3 mpThreadId = gl_LocalInvocationID;"));
        source.add(QStringLiteral("    %1(mpGroupOrigin, mpThreadId);").arg(entryName(pass)));
    }
    source.add(QStringLiteral("}"));

    if (generatedToFileLine) {
        *generatedToFileLine = source.fileLines;
    }
    return source.lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

void enableParallelShaderCompile(QOpenGLContext* ctx)
{
    if (!ctx) {
        return;
    }
    GLuint threads = 0xFFFFFFFFu;
    const QByteArray envThreads = qgetenv("WSCALING_COMPILER_THREADS");
    if (!envThreads.isEmpty()) {
        bool ok = false;
        const uint parsed = envThreads.toUInt(&ok);
        if (ok && parsed > 0) {
            threads = parsed;
        }
    }
    using MaxThreadsFn = void (*)(GLuint);
    if (auto fn = reinterpret_cast<MaxThreadsFn>(ctx->getProcAddress("glMaxShaderCompilerThreadsKHR"))) {
        fn(threads);
    } else if (auto fnArb = reinterpret_cast<MaxThreadsFn>(
                   ctx->getProcAddress("glMaxShaderCompilerThreadsARB"))) {
        fnArb(threads);
    }
}

namespace {

constexpr GLenum kSpirvBinaryFormat = 0x9551u;

struct SpirvProcs {
    using ShaderBinaryFn = void (*)(GLsizei count, const GLuint* shaders, GLenum binaryFormat,
                                    const void* binary, GLsizei length);
    using SpecializeShaderFn = void (*)(GLuint shader, const GLchar* pEntryPoint,
                                        GLuint numSpecializationConstants,
                                        const GLuint* pConstantIndex,
                                        const GLuint* pConstantValue);

    ShaderBinaryFn shaderBinary = nullptr;
    SpecializeShaderFn specializeShader = nullptr;
    QString validatorPath;
    bool ok = false;
};

SpirvProcs resolveSpirvProcs(QOpenGLContext* ctx, QOpenGLFunctions_4_3_Core* gl)
{
    SpirvProcs procs;
    if (qgetenv("WSCALING_DISABLE_FP16") == "1" || !ctx || !gl) {
        return procs;
    }

    GLint major = 0;
    GLint minor = 0;
    gl->glGetIntegerv(GL_MAJOR_VERSION, &major);
    gl->glGetIntegerv(GL_MINOR_VERSION, &minor);
    const bool hasSpirv = (major > 4 || (major == 4 && minor >= 6))
                          || ctx->hasExtension(QByteArrayLiteral("GL_ARB_gl_spirv"));
    if (!hasSpirv) {
        return procs;
    }

    procs.shaderBinary =
        reinterpret_cast<SpirvProcs::ShaderBinaryFn>(ctx->getProcAddress("glShaderBinary"));
    procs.specializeShader =
        reinterpret_cast<SpirvProcs::SpecializeShaderFn>(ctx->getProcAddress("glSpecializeShader"));
    if (!procs.specializeShader) {
        procs.specializeShader = reinterpret_cast<SpirvProcs::SpecializeShaderFn>(
            ctx->getProcAddress("glSpecializeShaderARB"));
    }
    if (!procs.shaderBinary || !procs.specializeShader) {
        return procs;
    }

    procs.validatorPath = QStandardPaths::findExecutable(QStringLiteral("glslangValidator"));
    procs.ok = !procs.validatorPath.isEmpty();
    return procs;
}

bool compileEffectSpirvFp16(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc, bool dumpShaders,
                            const EffectOption* inlineOption, const SpirvProcs& procs,
                            CompiledEffect* outResult, QString* failReason)
{
    const int n = desc.passes.size();
    CompiledEffect result;
    result.programs.resize(n);

    struct SpirvPass {
        int index = 0;
        QString source;
        QString cacheKey;
        QByteArray spvBytes;
        QString srcPath;
        QString spvPath;
        GLuint shader = 0;
        GLuint program = 0;
    };
    QVector<SpirvPass> passes(n);
    QVector<int> needsCompile;
    needsCompile.reserve(n);

    for (int i = 0; i < n; ++i) {
        SpirvPass& p = passes[i];
        p.index = i;
        p.source = generatePassSource(desc, i, nullptr, inlineOption, true);
        if (dumpShaders) {
            dumpSource(desc, desc.passes.at(i).index, p.source);
        }
        p.cacheKey = ShaderCache::isEnabled()
                         ? ShaderCache::computeKey(gl, QStringLiteral("SPIRV-FP16\n") + p.source)
                         : QString();
        if (!p.cacheKey.isEmpty()) {
            p.spvBytes = ShaderCache::loadSpirv(p.cacheKey);
        }
        if (p.spvBytes.isEmpty()) {
            needsCompile.append(i);
        }
    }

    auto cleanup = [&]() {
        for (SpirvPass& p : passes) {
            if (p.program != 0) {
                if (p.shader != 0) {
                    gl->glDetachShader(p.program, p.shader);
                }
                gl->glDeleteProgram(p.program);
                p.program = 0;
            }
            if (p.shader != 0) {
                gl->glDeleteShader(p.shader);
                p.shader = 0;
            }
        }
        releasePrograms(gl, &result);
    };

    if (!needsCompile.isEmpty()) {
        QTemporaryDir tempDir;
        if (!tempDir.isValid()) {
            *failReason = QStringLiteral("无法创建 SPIR-V 临时目录");
            cleanup();
            return false;
        }

        for (int idx : needsCompile) {
            SpirvPass& p = passes[idx];
            p.srcPath = tempDir.filePath(QStringLiteral("pass%1.comp").arg(idx));
            p.spvPath = tempDir.filePath(QStringLiteral("pass%1.spv").arg(idx));
            QFile srcFile(p.srcPath);
            if (!srcFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                *failReason = QStringLiteral("无法写入临时 shader 文件");
                cleanup();
                return false;
            }
            srcFile.write(p.source.toUtf8());
        }

        // 并行调用 glslangValidator 把各 pass GLSL 450 + FP16 编译为 SPIR-V
        const int batchSize = qMin(8, qMax(1, QThread::idealThreadCount()));
        for (int start = 0; start < needsCompile.size(); start += batchSize) {
            const int end = qMin(needsCompile.size(), start + batchSize);
            std::vector<std::unique_ptr<QProcess>> procsBatch;
            procsBatch.reserve(static_cast<size_t>(end - start));
            for (int k = start; k < end; ++k) {
                const SpirvPass& p = passes.at(needsCompile.at(k));
                auto proc = std::make_unique<QProcess>();
                proc->start(procs.validatorPath,
                            {QStringLiteral("-G"), QStringLiteral("--target-env"),
                             QStringLiteral("opengl"), QStringLiteral("-o"), p.spvPath,
                             p.srcPath});
                procsBatch.push_back(std::move(proc));
            }
            for (int k = start; k < end; ++k) {
                QProcess* proc = procsBatch[static_cast<size_t>(k - start)].get();
                const SpirvPass& p = passes.at(needsCompile.at(k));
                if (!proc->waitForFinished(15000)) {
                    proc->kill();
                    proc->waitForFinished(1000);
                    *failReason = QStringLiteral("glslangValidator 超时（pass %1）")
                                      .arg(desc.passes.at(p.index).index);
                    cleanup();
                    return false;
                }
                if (proc->exitStatus() != QProcess::NormalExit || proc->exitCode() != 0) {
                    const QString out = QString::fromUtf8(proc->readAllStandardOutput())
                                        + QLatin1Char('\n')
                                        + QString::fromUtf8(proc->readAllStandardError());
                    *failReason = QStringLiteral("glslangValidator 失败（pass %1）：%2")
                                      .arg(desc.passes.at(p.index).index)
                                      .arg(out.trimmed());
                    cleanup();
                    return false;
                }
            }
        }

        for (int idx : needsCompile) {
            SpirvPass& p = passes[idx];
            QFile spvFile(p.spvPath);
            if (!spvFile.open(QIODevice::ReadOnly)) {
                *failReason = QStringLiteral("读取 SPIR-V 失败");
                cleanup();
                return false;
            }
            p.spvBytes = spvFile.readAll();
            if (p.spvBytes.isEmpty()) {
                *failReason = QStringLiteral("SPIR-V 输出为空");
                cleanup();
                return false;
            }
            if (!p.cacheKey.isEmpty()) {
                ShaderCache::saveSpirv(p.cacheKey, p.spvBytes);
            }
        }
    }

    // 加载 SPIR-V 二进制、特化入口并提交链接（注意：不设 GL_PROGRAM_BINARY_RETRIEVABLE_HINT，也不调用 glGetProgramBinary 以绕过 Mesa 序列化缺陷）
    for (SpirvPass& p : passes) {
        while (gl->glGetError() != GL_NO_ERROR) {
        }
        p.shader = gl->glCreateShader(GL_COMPUTE_SHADER);
        procs.shaderBinary(1, &p.shader, kSpirvBinaryFormat, p.spvBytes.constData(),
                           static_cast<GLsizei>(p.spvBytes.size()));
        const GLenum binErr = gl->glGetError();
        if (binErr != GL_NO_ERROR) {
            *failReason =
                QStringLiteral("glShaderBinary 错误 0x%1").arg(QString::number(binErr, 16));
            cleanup();
            return false;
        }
        procs.specializeShader(p.shader, "main", 0, nullptr, nullptr);
        GLint compiled = 0;
        gl->glGetShaderiv(p.shader, GL_COMPILE_STATUS, &compiled);
        if (!compiled) {
            *failReason = QStringLiteral("glSpecializeShader 失败（pass %1）：%2")
                              .arg(desc.passes.at(p.index).index)
                              .arg(shaderLog(gl, p.shader).trimmed());
            cleanup();
            return false;
        }
        p.program = gl->glCreateProgram();
        gl->glAttachShader(p.program, p.shader);
        gl->glLinkProgram(p.program);
    }

    for (SpirvPass& p : passes) {
        GLint linked = 0;
        gl->glGetProgramiv(p.program, GL_LINK_STATUS, &linked);
        const QString linkLog = programLog(gl, p.program);
        gl->glDetachShader(p.program, p.shader);
        gl->glDeleteShader(p.shader);
        p.shader = 0;
        if (!linked) {
            *failReason = QStringLiteral("SPIR-V 链接失败（pass %1）：%2")
                              .arg(desc.passes.at(p.index).index)
                              .arg(linkLog.trimmed());
            cleanup();
            return false;
        }
        result.programs[p.index] = p.program;
        p.program = 0;
    }

    result.usedFp16Spirv = true;
    *outResult = std::move(result);
    return true;
}

CompiledEffect compileEffectStandard(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc,
                                     bool dumpShaders, const EffectOption* inlineOption)
{
    CompiledEffect result;
    const int n = desc.passes.size();
    result.programs.resize(n);
    if (n == 0) {
        return result;
    }

    enableParallelShaderCompile(QOpenGLContext::currentContext());

    struct PendingPass {
        int index = 0;
        QString source;
        QVector<int> generatedToFileLine;
        QString cacheKey;
        GLuint shader = 0;
        GLuint program = 0;
    };
    QVector<PendingPass> pending;
    pending.reserve(n);

    // Phase A: 命中缓存的直接加载；未命中的先批量提交 glCompileShader，让驱动多线程并行编译。
    for (int i = 0; i < n; ++i) {
        PendingPass p;
        p.index = i;
        p.source = generatePassSource(desc, i, &p.generatedToFileLine, inlineOption);
        if (dumpShaders) {
            dumpSource(desc, desc.passes.at(i).index, p.source);
        }
        p.cacheKey = ShaderCache::isEnabled() ? ShaderCache::computeKey(gl, p.source) : QString();
        if (!p.cacheKey.isEmpty()) {
            const GLuint cached = ShaderCache::loadProgram(gl, p.cacheKey);
            if (cached != 0) {
                result.programs[i] = cached;
                continue;
            }
        }
        QByteArray bytes = p.source.toUtf8();
        const char* text = bytes.constData();
        p.shader = gl->glCreateShader(GL_COMPUTE_SHADER);
        gl->glShaderSource(p.shader, 1, &text, nullptr);
        gl->glCompileShader(p.shader);
        pending.append(std::move(p));
    }

    // Phase B: 收集编译结果并为通过编译的通道批量提交 glLinkProgram。
    for (PendingPass& p : pending) {
        GLint compiled = 0;
        gl->glGetShaderiv(p.shader, GL_COMPILE_STATUS, &compiled);
        const QString log = shaderLog(gl, p.shader);
        if (!compiled) {
            CompileError error;
            error.passIndex = desc.passes.at(p.index).index;
            error.generatedSource = p.source;
            error.lineMapping =
                describeMapping(desc, p.generatedToFileLine, log, &error.logLineNumbers);
            error.log = error.lineMapping.isEmpty() ? log : log + QLatin1Char('\n') + error.lineMapping;
            result.errors.append(error);
            if (dumpShaders) {
                QFile file(QStringLiteral("/tmp/wsfx/%1.pass%2.log")
                               .arg(sanitized(desc.name.isEmpty() ? fileNameOf(desc.sourcePath)
                                                                  : desc.name))
                               .arg(desc.passes.at(p.index).index));
                if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    file.write(error.log.toUtf8());
                }
            }
            gl->glDeleteShader(p.shader);
            p.shader = 0;
            continue;
        }
        p.program = gl->glCreateProgram();
        gl->glProgramParameteri(p.program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        gl->glAttachShader(p.program, p.shader);
        gl->glLinkProgram(p.program);
    }

    // Phase C: 收集链接结果、写缓存并释放 shader 对象。
    for (PendingPass& p : pending) {
        if (p.shader == 0 || p.program == 0) {
            continue;
        }
        GLint linked = 0;
        gl->glGetProgramiv(p.program, GL_LINK_STATUS, &linked);
        const QString linkLog = programLog(gl, p.program);
        gl->glDetachShader(p.program, p.shader);
        gl->glDeleteShader(p.shader);
        p.shader = 0;

        if (!linked) {
            CompileError error;
            error.passIndex = desc.passes.at(p.index).index;
            error.generatedSource = p.source;
            error.log = QStringLiteral("链接失败：\n") + linkLog;
            error.lineMapping =
                describeMapping(desc, p.generatedToFileLine, linkLog, &error.logLineNumbers);
            if (!error.lineMapping.isEmpty()) {
                error.log += QLatin1Char('\n') + error.lineMapping;
            }
            result.errors.append(error);
            gl->glDeleteProgram(p.program);
            p.program = 0;
            continue;
        }

        if (!p.cacheKey.isEmpty()) {
            ShaderCache::saveProgram(gl, p.cacheKey, p.program);
        }
        result.programs[p.index] = p.program;
    }

    return result;
}

} // namespace

bool supportsSpirvFp16(QOpenGLFunctions_4_3_Core* gl)
{
    return resolveSpirvProcs(QOpenGLContext::currentContext(), gl).ok;
}

CompiledEffect compileEffect(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc, bool dumpShaders,
                             const EffectOption* inlineOption)
{
    if (desc.fp16 && !desc.passes.isEmpty()) {
        const SpirvProcs procs = resolveSpirvProcs(QOpenGLContext::currentContext(), gl);
        if (procs.ok) {
            QString failReason;
            CompiledEffect fp16Result;
            if (compileEffectSpirvFp16(gl, desc, dumpShaders, inlineOption, procs, &fp16Result,
                                       &failReason)) {
                return fp16Result;
            }
            std::fprintf(stderr, "[compiler] %s: FP16 SPIR-V 编译失败，回退到 FP32 GLSL（%s）\n",
                         qPrintable(desc.name), qPrintable(failReason.simplified().left(240)));
            std::fflush(stderr);
        }
    }
    return compileEffectStandard(gl, desc, dumpShaders, inlineOption);
}

void releasePrograms(QOpenGLFunctions_4_3_Core* gl, CompiledEffect* compiled)
{
    if (!gl || !compiled) {
        return;
    }
    for (unsigned int program : compiled->programs) {
        if (program != 0) {
            gl->glDeleteProgram(program);
        }
    }
    compiled->programs.clear();
    compiled->errors.clear();
}

} // namespace magpiefx
