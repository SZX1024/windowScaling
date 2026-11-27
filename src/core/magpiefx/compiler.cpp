#include "compiler.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QOpenGLFunctions_4_3_Core>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QTextStream>

#include <algorithm>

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
                           QVector<int>* generatedToFileLine)
{
    if (passIndex < 0 || passIndex >= desc.passes.size()) {
        return QString();
    }

    const EffectPass& pass = desc.passes.at(passIndex);
    GeneratedSource source;

    // --- 引擎前言 ---
    source.add(QStringLiteral("#version 430 core"));
    source.add(QStringLiteral("layout(local_size_x = %1, local_size_y = %2, local_size_z = %3) in;")
                   .arg(pass.threadsX)
                   .arg(pass.threadsY)
                   .arg(pass.threadsZ));
    source.add(QString());
    source.add(QStringLiteral("#define MF1 float"));
    source.add(QStringLiteral("#define MF2 vec2"));
    source.add(QStringLiteral("#define MF3 vec3"));
    source.add(QStringLiteral("#define MF4 vec4"));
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
    source.add(QStringLiteral("uniform uvec2 uInputSize;"));
    source.add(QStringLiteral("uniform uvec2 uOutputSize;"));
    source.add(QStringLiteral("uniform vec2 uInputPt;"));
    source.add(QStringLiteral("uniform vec2 uOutputPt;"));
    source.add(QStringLiteral("uniform vec2 uScale;"));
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

    // --- 参数（uniform）---
    if (!desc.params.isEmpty()) {
        source.add(QStringLiteral("// 参数"));
        for (const EffectParameter& parameter : desc.params) {
            source.add(QStringLiteral("uniform %1 %2;")
                           .arg(parameterType(parameter), parameter.name));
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
    for (const QString& name : pass.in) {
        source.add(QStringLiteral("uniform sampler2D %1;").arg(name));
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
        const QString outName = pass.out.isEmpty() ? QStringLiteral("OUTPUT") : pass.out.first();
        source.add(QStringLiteral("    uvec2 mpPixel = gl_GlobalInvocationID.xy;"));
        source.add(QStringLiteral("    if (any(greaterThanEqual(mpPixel, GetOutputSize()))) return;"));
        source.add(QStringLiteral("    MF4 mpColor = %1(vec2(mpPixel));").arg(entryName(pass)));
        source.add(QStringLiteral("    imageStore(%1, ivec2(mpPixel), mpColor);").arg(outName));
    } else {
        // 一个 workgroup 覆盖 MP_BLOCK_* 大小的 tile；入口按 NUM_THREADS 步进调用，
        // 保证 tile 内每个像素都被处理（NUM_THREADS 可以小于 BLOCK_SIZE）。
        source.add(QStringLiteral("    uvec2 mpGroupOrigin = gl_WorkGroupID.xy * uvec2(MP_BLOCK_WIDTH, MP_BLOCK_HEIGHT);"));
        source.add(QStringLiteral("    uvec3 mpThreadId = gl_LocalInvocationID;"));
        source.add(QStringLiteral("    for (uint mpOy = 0u; mpOy < uint(MP_BLOCK_HEIGHT); mpOy += uint(MP_NUM_THREADS_Y)) {"));
        source.add(QStringLiteral("        for (uint mpOx = 0u; mpOx < uint(MP_BLOCK_WIDTH); mpOx += uint(MP_NUM_THREADS_X)) {"));
        source.add(QStringLiteral("            %1(mpGroupOrigin + uvec2(mpOx, mpOy), mpThreadId);").arg(entryName(pass)));
        source.add(QStringLiteral("        }"));
        source.add(QStringLiteral("    }"));
    }
    source.add(QStringLiteral("}"));

    if (generatedToFileLine) {
        *generatedToFileLine = source.fileLines;
    }
    return source.lines.join(QLatin1Char('\n')) + QLatin1Char('\n');
}

CompiledEffect compileEffect(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc, bool dumpShaders)
{
    CompiledEffect result;
    result.programs.resize(desc.passes.size());

    for (int i = 0; i < desc.passes.size(); ++i) {
        QVector<int> generatedToFileLine;
        const QString source = generatePassSource(desc, i, &generatedToFileLine);
        if (dumpShaders) {
            dumpSource(desc, desc.passes.at(i).index, source);
        }

        QByteArray bytes = source.toUtf8();
        const char* text = bytes.constData();
        const GLuint shader = gl->glCreateShader(GL_COMPUTE_SHADER);
        gl->glShaderSource(shader, 1, &text, nullptr);
        gl->glCompileShader(shader);

        GLint compiled = 0;
        gl->glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
        const QString log = shaderLog(gl, shader);

        if (!compiled) {
            CompileError error;
            error.passIndex = desc.passes.at(i).index;
            error.generatedSource = source;
            error.lineMapping = describeMapping(desc, generatedToFileLine, log, &error.logLineNumbers);
            error.log = error.lineMapping.isEmpty() ? log : log + QLatin1Char('\n') + error.lineMapping;
            result.errors.append(error);
            if (dumpShaders) {
                QFile file(QStringLiteral("/tmp/wsfx/%1.pass%2.log")
                               .arg(sanitized(desc.name.isEmpty() ? fileNameOf(desc.sourcePath)
                                                                  : desc.name))
                               .arg(desc.passes.at(i).index));
                if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    file.write(error.log.toUtf8());
                }
            }
            gl->glDeleteShader(shader);
            continue;
        }

        const GLuint program = gl->glCreateProgram();
        gl->glAttachShader(program, shader);
        gl->glLinkProgram(program);
        GLint linked = 0;
        gl->glGetProgramiv(program, GL_LINK_STATUS, &linked);
        const QString linkLog = programLog(gl, program);
        gl->glDetachShader(program, shader);
        gl->glDeleteShader(shader);

        if (!linked) {
            CompileError error;
            error.passIndex = desc.passes.at(i).index;
            error.generatedSource = source;
            error.log = QStringLiteral("链接失败：\n") + linkLog;
            error.lineMapping = describeMapping(desc, generatedToFileLine, linkLog, &error.logLineNumbers);
            if (!error.lineMapping.isEmpty()) {
                error.log += QLatin1Char('\n') + error.lineMapping;
            }
            result.errors.append(error);
            gl->glDeleteProgram(program);
            continue;
        }

        result.programs[i] = program;
    }

    return result;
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
