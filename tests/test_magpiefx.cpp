// test_magpiefx：MagpieFX-GLSL 引擎单元/集成测试（不依赖 Qt Test）。
// 编译用例需要 GL 上下文；拿不到上下文时跳过并明确提示（解析用例仍然全部执行）。

#include "compiler.h"
#include "effect_drawer.h"
#include "expr.h"
#include "parser.h"
#include "pipeline.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_4_3_Core>
#include <QOpenGLVersionFunctionsFactory>
#include <QOffscreenSurface>
#include <QSurfaceFormat>
#include <QTemporaryDir>

#include <cstdio>

using namespace magpiefx;

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* expression, const char* file, int line)
{
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("FAIL %s:%d: %s\n", file, line, expression);
    }
}

#define CHECK(cond) check((cond), #cond, __FILE__, __LINE__)

void section(const char* name)
{
    std::printf("[测试] %s\n", name);
}

const QString& baseEffect()
{
    static const QString text = QStringLiteral(R"GLSL(//!MAGPIE EFFECT
//!VERSION 1
//!SORT_NAME Base

//!TEXTURE
Texture2D INPUT;

//!TEXTURE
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
    imageStore(OUTPUT, ivec2(p), vec4(1.0));
}
)GLSL");
    return text;
}

QString replaceOnce(const QString& text, const QString& from, const QString& to)
{
    QString result = text;
    const int index = result.indexOf(from);
    if (index >= 0) {
        result.replace(index, from.size(), to);
    }
    return result;
}

const char* kTextureTmpWithFormat = R"GLSL(//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
//!FORMAT R16G16B16A16_FLOAT
Texture2D tmp;

)GLSL";

const char* kTextureTmpWithoutFormat = R"GLSL(//!TEXTURE
//!WIDTH INPUT_WIDTH
//!HEIGHT INPUT_HEIGHT
Texture2D tmp;

)GLSL";

const char* kSecondPassWritingTmp = R"GLSL(//!PASS 2
//!IN INPUT
//!OUT tmp
//!BLOCK_SIZE 16, 16
//!NUM_THREADS 8, 8, 1
void Pass2(uint2 blockStart, uint3 threadId)
{
    imageStore(tmp, ivec2(blockStart + threadId.xy), vec4(0.0));
}
)GLSL";

bool hasError(const ParseResult& result, const QString& needle)
{
    for (const ParseError& error : result.errors) {
        if (error.message.contains(needle) && error.line > 0) {
            return true;
        }
    }
    return false;
}

void testExpression()
{
    section("尺寸表达式求值");
    ExprContext context;
    context.inputWidth = 1920;
    context.inputHeight = 1080;
    context.outputWidth = 3840;
    context.outputHeight = 2160;
    context.hasInput = true;
    context.hasOutput = true;

    const ExprResult precedence = evaluateExpr("2 + 3 * 4", context);
    CHECK(precedence.ok);
    CHECK(precedence.value == 14.0);

    const ExprResult parens = evaluateExpr("(2 + 3) * 4", context);
    CHECK(parens.ok);
    CHECK(parens.value == 20.0);

    const ExprResult leftAssoc = evaluateExpr("8 - 2 - 1", context);
    CHECK(leftAssoc.ok);
    CHECK(leftAssoc.value == 5.0);

    const ExprResult variable = evaluateExpr("INPUT_WIDTH * 2", context);
    CHECK(variable.ok);
    CHECK(variable.value == 3840.0);

    const ExprResult divide = evaluateExpr("INPUT_WIDTH / 3", context);
    CHECK(divide.ok);
    CHECK(divide.value == 640.0);

    const ExprResult divisionByZero = evaluateExpr("INPUT_WIDTH / 0", context);
    CHECK(!divisionByZero.ok);
    CHECK(!divisionByZero.error.empty());

    const ExprResult unknown = evaluateExpr("OUTPUT_HEIGTH * 2", context);
    CHECK(!unknown.ok);

    const ExprResult unavailable = evaluateExpr("OUTPUT_WIDTH / 2", ExprContext());
    CHECK(!unavailable.ok);
}

void testValidationErrors()
{
    section("规格校验：缺 VERSION / 参数越界 / 通道号 / OUTPUT / FORMAT");

    EffectDesc desc;
    const ParseResult missingVersion = parseEffectText(
        replaceOnce(baseEffect(), QStringLiteral("//!VERSION 1\n"), QString()), QStringLiteral("missing_version.glsl"), &desc);
    CHECK(!missingVersion.ok);
    CHECK(hasError(missingVersion, QStringLiteral("VERSION")));
    CHECK(!missingVersion.errors.isEmpty() && missingVersion.errors.first().toString().contains(QLatin1Char(':')));

    QString badParam = baseEffect();
    badParam = replaceOnce(badParam, QStringLiteral("//!TEXTURE\nTexture2D INPUT;"),
                           QStringLiteral("//!PARAMETER\n//!LABEL Sharpness\n//!DEFAULT 2\n//!MIN 0\n//!MAX 1\n//!STEP 0.01\nfloat sharpness;\n\n//!TEXTURE\nTexture2D INPUT;"));
    EffectDesc paramDesc;
    const ParseResult badParamResult = parseEffectText(badParam, QStringLiteral("bad_param.glsl"), &paramDesc);
    CHECK(!badParamResult.ok);
    CHECK(hasError(badParamResult, QStringLiteral("默认值")));
    CHECK(paramDesc.params.size() == 1);
    CHECK(paramDesc.params.first().name == QLatin1String("sharpness"));

    EffectDesc gapDesc;
    const ParseResult gap = parseEffectText(
        replaceOnce(baseEffect(), QStringLiteral("//!PASS 1"), QStringLiteral("//!PASS 2")),
        QStringLiteral("gap.glsl"), &gapDesc);
    CHECK(!gap.ok);
    CHECK(hasError(gap, QStringLiteral("通道号")));

    QString outputNotLast = baseEffect();
    outputNotLast = replaceOnce(outputNotLast, QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;"),
                                QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;\n\n") + QString::fromUtf8(kTextureTmpWithFormat));
    outputNotLast += QString::fromUtf8(kSecondPassWritingTmp);
    EffectDesc outputNotLastDesc;
    const ParseResult outputNotLastResult = parseEffectText(outputNotLast, QStringLiteral("output_not_last.glsl"), &outputNotLastDesc);
    CHECK(!outputNotLastResult.ok);
    CHECK(hasError(outputNotLastResult, QStringLiteral("不能写 OUTPUT")));

    QString outputMissing = baseEffect();
    outputMissing = replaceOnce(outputMissing, QStringLiteral("//!OUT OUTPUT"), QStringLiteral("//!OUT tmp"));
    outputMissing = replaceOnce(outputMissing, QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;"),
                                QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;\n\n") + QString::fromUtf8(kTextureTmpWithFormat));
    EffectDesc outputMissingDesc;
    const ParseResult outputMissingResult = parseEffectText(outputMissing, QStringLiteral("output_missing.glsl"), &outputMissingDesc);
    CHECK(!outputMissingResult.ok);
    CHECK(hasError(outputMissingResult, QStringLiteral("必须且只能")));

    QString missingFormat = baseEffect();
    missingFormat = replaceOnce(missingFormat, QStringLiteral("//!OUT OUTPUT"), QStringLiteral("//!OUT tmp"));
    missingFormat = replaceOnce(missingFormat, QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;"),
                                QStringLiteral("//!TEXTURE\nTexture2D OUTPUT;\n\n") + QString::fromUtf8(kTextureTmpWithoutFormat));
    EffectDesc missingFormatDesc;
    const ParseResult missingFormatResult = parseEffectText(missingFormat, QStringLiteral("missing_format.glsl"), &missingFormatDesc);
    CHECK(!missingFormatResult.ok);
    CHECK(hasError(missingFormatResult, QStringLiteral("缺少 //!FORMAT")));

    EffectDesc unknownFormatDesc;
    const ParseResult unknownFormat = parseEffectText(
        replaceOnce(baseEffect(), QStringLiteral("Texture2D OUTPUT;"),
                    QStringLiteral("//!FORMAT RGB565\nTexture2D OUTPUT;")),
        QStringLiteral("unknown_format.glsl"), &unknownFormatDesc);
    CHECK(!unknownFormat.ok);
    CHECK(hasError(unknownFormat, QStringLiteral("不受支持")));

    EffectDesc invalidExprDesc;
    const ParseResult invalidExpr = parseEffectText(
        replaceOnce(baseEffect(), QStringLiteral("Texture2D OUTPUT;"),
                    QStringLiteral("//!WIDTH INPUT_WIDTH * NOPE\n//!HEIGHT INPUT_HEIGHT\nTexture2D OUTPUT;")),
        QStringLiteral("bad_expr.glsl"), &invalidExprDesc);
    CHECK(!invalidExpr.ok);
    CHECK(hasError(invalidExpr, QStringLiteral("表达式")));

    EffectDesc baseDesc;
    const ParseResult baseResult = parseEffectText(baseEffect(), QStringLiteral("base.glsl"), &baseDesc);
    CHECK(baseResult.ok);
    CHECK(baseDesc.passes.size() == 1);
    CHECK(baseDesc.passes.first().blockX == 16);
    CHECK(baseDesc.passes.first().entryName == QLatin1String("Pass1"));
}

void writeEffect(const QString& path, const QString& sortName)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return;
    }
    file.write(replaceOnce(baseEffect(), QStringLiteral("//!SORT_NAME Base"),
                           QStringLiteral("//!SORT_NAME %1").arg(sortName))
                   .toUtf8());
}

void testScanOverrideAndOrder()
{
    section("scanDirectories 递归 / 用户覆盖内置 / 按 sortName 排序");
    QTemporaryDir builtin;
    QTemporaryDir user;
    CHECK(builtin.isValid());
    CHECK(user.isValid());

    writeEffect(builtin.path() + QStringLiteral("/Nested/Beta.glsl"), QStringLiteral("Zeta"));
    writeEffect(builtin.path() + QStringLiteral("/Alpha.glsl"), QStringLiteral("AlphaBuiltin"));
    writeEffect(user.path() + QStringLiteral("/Alpha.glsl"), QStringLiteral("AlphaUser"));

    const QVector<EffectEntry> catalog = scanDirectories({builtin.path(), user.path()});
    CHECK(catalog.size() == 2);
    const EffectEntry* alpha = findEffect(catalog, QStringLiteral("Alpha"));
    CHECK(alpha != nullptr);
    if (alpha) {
        CHECK(alpha->desc.sortName == QLatin1String("AlphaUser"));
        CHECK(QFileInfo(alpha->path).absolutePath() == QFileInfo(user.path()).absoluteFilePath());
        CHECK(alpha->passCount == 1);
    }
    const EffectEntry* nested = findEffect(catalog, QStringLiteral("Nested/Beta"));
    CHECK(nested != nullptr);
    if (nested) {
        CHECK(nested->desc.sortName == QLatin1String("Zeta"));
    }
    if (catalog.size() == 2) {
        CHECK(catalog.at(0).desc.sortName == QLatin1String("AlphaUser"));
        CHECK(catalog.at(1).desc.sortName == QLatin1String("Zeta"));
    }
}

void testHeaderOnly()
{
    section("parseHeaderOnly 只解析到 PASS 之前");
    EffectDesc desc;
    const ParseResult result = parseHeaderOnly(baseEffect(), QStringLiteral("header.glsl"), &desc);
    CHECK(result.ok);
    CHECK(desc.passes.isEmpty());
    CHECK(desc.textures.size() == 2);
    CHECK(desc.samplers.size() == 1);
    CHECK(desc.sortName == QLatin1String("Base"));
}

void testBuiltinEffects(QOpenGLFunctions_4_3_Core* gl)
{
    section("内置效果全量解析 + 抽样编译");
    const QVector<EffectEntry> catalog = scanDefaultDirectories();
    CHECK(catalog.size() >= 4);

    QStringList names;
    for (const EffectEntry& entry : catalog) {
        names.append(entry.name);
    }
    std::printf("  目录: %s\n", names.join(QStringLiteral(", ")).toLocal8Bit().constData());
    for (const char* expected : {"Bilinear", "Bicubic", "CAS/CAS", "Deband"}) {
        CHECK(findEffect(catalog, QString::fromLatin1(expected)) != nullptr);
    }

    for (const EffectEntry& entry : catalog) {
        EffectDesc desc;
        ParseResult result;
        const bool loaded = loadEffect(entry, &desc, &result);
        std::printf("  %-10s 解析=%s 通道=%d 参数=%d 可缩放=%s\n", entry.name.toLocal8Bit().constData(),
                    result.ok ? "OK" : "FAIL", static_cast<int>(desc.passes.size()),
                    static_cast<int>(desc.params.size()), desc.canScale ? "是" : "否");
        CHECK(loaded);
        CHECK(result.ok);
        CHECK(!desc.passes.isEmpty());
        // canScale 与"OUTPUT 是否声明了固定尺寸"必须一致（移植的 Anime4K/CuNNy 是固定 2x）
        bool outputHasFixedSize = false;
        for (const EffectTexture& texture : desc.textures) {
            if (texture.isOutput && texture.hasSize) {
                outputHasFixedSize = true;
            }
        }
        CHECK(desc.canScale == !outputHasFixedSize);
        CHECK(desc.passes.last().out == QStringList{QStringLiteral("OUTPUT")});
        CHECK(entry.passCount == desc.passes.size());

        // 全部解析，但编译只抽样（CuNNy-8x32 单个 shader 上百万字符，全量编译会让 CTest 超时）
        static const QStringList compileWhitelist = {
            QStringLiteral("Bilinear"),       QStringLiteral("Bicubic"),
            QStringLiteral("CAS/CAS"),        QStringLiteral("Deband"),
            QStringLiteral("Lanczos"),        QStringLiteral("FSR/FSR_EASU"),
            QStringLiteral("FSR/FSR_RCAS"),   QStringLiteral("Anime4K/Anime4K_Upscale_S"),
            QStringLiteral("CuNNy2/CuNNy-4x12-NVL"),
        };
        if (!gl || !result.ok || !compileWhitelist.contains(entry.name)) {
            continue;
        }
        const CompiledEffect compiled = compileEffect(gl, desc, false);
        if (!compiled.ok()) {
            for (const CompileError& error : compiled.errors) {
                std::printf("  编译失败 pass %d:\n%s\n", error.passIndex, error.log.toLocal8Bit().constData());
            }
        }
        CHECK(compiled.ok());
        CompiledEffect mutableCompiled = compiled;
        releasePrograms(gl, &mutableCompiled);
    }
}

void testOutputSize()
{
    section("配方层尺寸计算");
    EffectDesc desc;
    ParseResult result;
    const QVector<EffectEntry> catalog = scanDefaultDirectories();
    const EffectEntry* bilinear = findEffect(catalog, QStringLiteral("Bilinear"));
    CHECK(bilinear != nullptr);
    if (!bilinear) {
        return;
    }
    loadEffect(*bilinear, &desc, &result);
    CHECK(result.ok);

    EffectOption option;
    option.name = QStringLiteral("Bilinear");
    option.scale = QSizeF(2.0, 2.0);
    option.scalingType = ScalingType::Normal;
    CHECK(EffectDrawer::computeOutputSize(desc, option, QSize(640, 360), QSize(1280, 720)) == QSize(1280, 720));

    option.scalingType = ScalingType::Absolute;
    option.scale = QSizeF(320.0, 200.0);
    CHECK(EffectDrawer::computeOutputSize(desc, option, QSize(640, 360), QSize(1280, 720)) == QSize(320, 200));

    option.scalingType = ScalingType::Fit;
    option.scale = QSizeF(1.0, 1.0);
    CHECK(EffectDrawer::computeOutputSize(desc, option, QSize(640, 360), QSize(1280, 720)) == QSize(1280, 720));
    CHECK(EffectDrawer::computeOutputSize(desc, option, QSize(640, 360), QSize(1280, 1280)) == QSize(1280, 720));

    option.scalingType = ScalingType::Fill;
    CHECK(EffectDrawer::computeOutputSize(desc, option, QSize(640, 360), QSize(1280, 800)) == QSize(1280, 800));
}

} // namespace

int main(int argc, char** argv)
{
    if (qgetenv("DISPLAY").isEmpty() && qgetenv("WAYLAND_DISPLAY").isEmpty()
        && qgetenv("QT_QPA_PLATFORM").isEmpty()) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QGuiApplication app(argc, argv);

    testExpression();
    testValidationErrors();
    testHeaderOnly();
    testScanOverrideAndOrder();
    testOutputSize();

    QSurfaceFormat format;
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    QSurfaceFormat::setDefaultFormat(format);

    QOffscreenSurface surface;
    surface.setFormat(format);
    surface.create();
    QOpenGLContext context;
    context.setFormat(format);
    QOpenGLFunctions_4_3_Core* gl = nullptr;
    if (surface.isValid() && context.create() && context.makeCurrent(&surface)) {
        gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(&context);
        if (gl) {
            gl->initializeOpenGLFunctions();
        }
    }

#ifdef HAVE_GL
    if (gl) {
        testBuiltinEffects(gl);
    } else {
        section("4 个内置效果解析 + 编译");
        std::printf("  跳过 GL 编译用例（无可用 OpenGL 4.3 上下文），仅验证解析\n");
        testBuiltinEffects(nullptr);
    }
#else
    section("4 个内置效果解析");
    testBuiltinEffects(nullptr);
#endif

    if (gl) {
        context.doneCurrent();
    }

    std::printf("\n断言 %d 个，失败 %d 个 -> %s\n", g_checks, g_failures,
                g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
