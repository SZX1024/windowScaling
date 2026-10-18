// effects-probe：MagpieFX-GLSL 效果引擎的命令行探针（headless）。
//   --list [dir]
//   --check <name>
//   --run "A,B" --size WxH --out path [--params <name> --set k=v ...]

#include "compiler.h"
#include "effect_drawer.h"
#include "parser.h"
#include "pipeline.h"

#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImage>
#include <QOpenGLContext>
#include <QOpenGLFunctions_4_3_Core>
#include <QOpenGLVersionFunctionsFactory>
#include <QOffscreenSurface>
#include <QString>
#include <QStringList>
#include <QSizeF>
#include <QSurfaceFormat>
#include <QTextStream>

#include <cmath>

using namespace magpiefx;

namespace {

QTextStream& out()
{
    static QTextStream stream(stdout);
    return stream;
}

QString sizeText(const QSize& size)
{
    return QStringLiteral("%1x%2").arg(size.width()).arg(size.height());
}

void usage()
{
    out() << "用法:\n"
          << "  effects-probe --list [dir]\n"
          << "  effects-probe --check <name>\n"
          << "  effects-probe --run \"Bilinear,CAS/CAS\" [--size 1280x720] [--scale 2] [--out /tmp/out.png]\n"
          << "                 [--params <name> --set k=v ...]\n";
    out().flush();
}

struct Options {
    bool list = false;
    QString listDir;
    QString check;
    bool run = false;
    QString chain;
    QSize size = QSize(1280, 720);
    QString outPath;
    QString paramsEffect;
    QVector<QPair<QString, double>> sets;
    QSizeF scale = QSizeF(1.0, 1.0);
    bool hasScale = false;
};

bool parseSize(const QString& text, QSize* size)
{
    const QStringList parts = text.split(QLatin1Char('x'));
    if (parts.size() != 2) {
        return false;
    }
    bool okWidth = false;
    bool okHeight = false;
    const int width = parts.at(0).toInt(&okWidth);
    const int height = parts.at(1).toInt(&okHeight);
    if (!okWidth || !okHeight || width <= 0 || height <= 0) {
        return false;
    }
    *size = QSize(width, height);
    return true;
}

QStringList scanRoots(const QString& explicitDir)
{
    if (!explicitDir.isEmpty()) {
        return {QDir(explicitDir).absolutePath()};
    }
    return {builtinEffectsDir(), userEffectsDir()};
}

void printCatalog(const QVector<EffectEntry>& catalog, const QStringList& roots)
{
    QStringList shown;
    for (const QString& root : roots) {
        if (!root.isEmpty()) {
            shown.append(root);
        }
    }
    out() << "扫描目录: " << (shown.isEmpty() ? QStringLiteral("(无)") : shown.join(QStringLiteral(", "))) << "\n";
    out() << QStringLiteral("%1 %2 %3 %4 %5 %6 %7\n")
                 .arg("名称", -28)
                 .arg("排序名", -16)
                 .arg("参数", 4)
                 .arg("可缩放", 6)
                 .arg("通道", 4)
                 .arg("大小", 8)
                 .arg("路径");
    int totalBytes = 0;
    for (const EffectEntry& entry : catalog) {
        const QString sortName = entry.desc.sortName.isEmpty() ? entry.name : entry.desc.sortName;
        const qint64 bytes = QFileInfo(entry.path).size();
        totalBytes += static_cast<int>(bytes);
        out() << QStringLiteral("%1 %2 %3 %4 %5 %6 %7\n")
                     .arg(entry.name, -28)
                     .arg(sortName, -16)
                     .arg(QString::number(entry.desc.params.size()), 4)
                     .arg(entry.desc.canScale ? QStringLiteral("是") : QStringLiteral("否"), 6)
                     .arg(QString::number(entry.passCount), 4)
                     .arg(QString::number(bytes) + QStringLiteral("B"), 8)
                     .arg(entry.path);
        if (!entry.headerOk) {
            out() << "    ! 头部解析失败: " << entry.path << "\n";
        }
    }
    out() << "共 " << catalog.size() << " 个效果，合计 " << totalBytes << " 字节\n";
    out().flush();
}

bool createContext(QOpenGLContext* context, QOffscreenSurface* surface,
                   QOpenGLFunctions_4_3_Core** glOut)
{
    QSurfaceFormat format;
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(0);
    format.setStencilBufferSize(0);
    QSurfaceFormat::setDefaultFormat(format);

    surface->setFormat(format);
    surface->create();
    if (!surface->isValid()) {
        out() << "错误: 无法创建离屏表面（需要 DISPLAY 或 EGL）\n";
        out().flush();
        return false;
    }

    context->setFormat(format);
    if (!context->create()) {
        out() << "错误: 无法创建 OpenGL 上下文\n";
        out().flush();
        return false;
    }
    if (!context->makeCurrent(surface)) {
        out() << "错误: makeCurrent 失败\n";
        out().flush();
        return false;
    }

    auto* gl = QOpenGLVersionFunctionsFactory::get<QOpenGLFunctions_4_3_Core>(context);
    if (!gl) {
        out() << "错误: 无法获取 OpenGL 4.3 Core 函数表\n";
        out().flush();
        return false;
    }
    gl->initializeOpenGLFunctions();
    *glOut = gl;
    return true;
}

int doList(const Options& options)
{
    const QStringList roots = scanRoots(options.listDir);
    const QVector<EffectEntry> catalog = scanDirectories(roots);
    printCatalog(catalog, roots);
    return 0;
}

int doCheck(QOpenGLFunctions_4_3_Core* gl, const Options& options)
{
    const QVector<EffectEntry> catalog = scanDefaultDirectories();
    const EffectEntry* entry = findEffect(catalog, options.check);
    if (!entry) {
        out() << "错误: 未找到效果 '" << options.check << "'\n";
        out() << "可用效果: ";
        QStringList names;
        for (const EffectEntry& e : catalog) {
            names.append(e.name);
        }
        out() << names.join(QStringLiteral(", ")) << "\n";
        out().flush();
        return 1;
    }

    EffectDesc desc;
    ParseResult parse;
    const bool loaded = loadEffect(*entry, &desc, &parse);
    Q_UNUSED(loaded);
    out() << "[检查] " << entry->name << "  (" << entry->path << ")\n";
    out() << "  参数 " << desc.params.size() << " / 纹理 " << desc.textures.size() << " / 采样器 "
          << desc.samplers.size() << " / 通道 " << desc.passes.size() << " / 可缩放 "
          << (desc.canScale ? "是" : "否") << "\n";
    if (!parse.ok) {
        out() << "  解析失败:\n" << parse.toString() << "\n";
        out().flush();
        return 1;
    }

    const bool dump = qgetenv("WSCALING_DUMP_SHADERS") == "1";
    const CompiledEffect compiled = compileEffect(gl, desc, dump);
    if (dump) {
        out() << "  [dump] 生成源码已写入 /tmp/wsfx/\n";
    }

    int failed = 0;
    for (int i = 0; i < desc.passes.size(); ++i) {
        const EffectPass& pass = desc.passes.at(i);
        const QString source = generatePassSource(desc, i);
        QString log;
        for (const CompileError& error : compiled.errors) {
            if (error.passIndex == pass.index) {
                log = error.log;
                break;
            }
        }
        out() << "  pass " << pass.index << " (" << pass.entryName << ", " << pass.style << "): 生成 "
              << source.count(QLatin1Char('\n')) << " 行, ";
        if (log.isEmpty() && i < compiled.programs.size() && compiled.programs.at(i) != 0) {
            out() << "编译+链接 OK, 日志: (无)\n";
        } else {
            out() << "失败, 日志:\n" << log << "\n";
            ++failed;
        }
    }

    CompiledEffect mutableCompiled = compiled;
    releasePrograms(gl, &mutableCompiled);
    out() << (failed == 0 ? "[检查] 通过\n" : "[检查] 失败\n");
    out().flush();
    return failed == 0 ? 0 : 1;
}

QImage makeInputImage(int width, int height)
{
    QImage image(width, height, QImage::Format_RGBA8888);
    for (int y = 0; y < height; ++y) {
        uchar* line = image.scanLine(y);
        for (int x = 0; x < width; ++x) {
            const double fx = static_cast<double>(x) / (width - 1);
            const double fy = static_cast<double>(y) / (height - 1);
            double r = 20.0 + 180.0 * fx;
            double g = 30.0 + 150.0 * fy;
            double b = 40.0 + 140.0 * (0.5 + 0.5 * std::sin(fx * 6.2831853 + fy * 3.0));

            // 硬边（条纹 + 圆环），用于观察锐化/去色带的实际差异
            const int stripe = (x / 24) % 6;
            if (stripe == 2) {
                r += 45.0;
                g += 30.0;
                b += 15.0;
            }
            // 高频细节（1px 棋盘），让锐化/去色带参数在输出上可见
            const int detail = ((x ^ y) & 1) ? 6 : -6;
            r += detail;
            g += detail;
            b += detail;

            const double dx = fx - 0.5;
            const double dy = fy - 0.5;
            const double radius = std::sqrt(dx * dx + dy * dy);
            if (radius > 0.24 && radius < 0.27) {
                r = 240.0 - 120.0 * fy;
                g = 230.0 - 100.0 * fx;
                b = 210.0;
            }

            line[x * 4 + 0] = static_cast<uchar>(qBound(0, static_cast<int>(r), 255));
            line[x * 4 + 1] = static_cast<uchar>(qBound(0, static_cast<int>(g), 255));
            line[x * 4 + 2] = static_cast<uchar>(qBound(0, static_cast<int>(b), 255));
            line[x * 4 + 3] = 255;
        }
    }
    return image;
}

unsigned int uploadTexture(QOpenGLFunctions_4_3_Core* gl, const QImage& image)
{
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    unsigned int texture = 0;
    gl->glGenTextures(1, &texture);
    gl->glBindTexture(GL_TEXTURE_2D, texture);
    gl->glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, rgba.width(), rgba.height());
    gl->glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, rgba.width(), rgba.height(), GL_RGBA,
                        GL_UNSIGNED_BYTE, rgba.constBits());
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl->glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    return texture;
}

QImage readback(QOpenGLFunctions_4_3_Core* gl, unsigned int texture, const QSize& size)
{
    QImage image(size, QImage::Format_RGBA8888);
    gl->glBindTexture(GL_TEXTURE_2D, texture);
    gl->glGetTexImage(GL_TEXTURE_2D, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.bits());
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    return image;
}

struct RunResult {
    bool ok = false;
    bool syncTiming = false;
    QImage image;
    QSize outputSize;
    QVector<EffectStage> stages;
    QVector<EffectPassTiming> timings;
    QStringList errors;
};

RunResult executeChain(QOpenGLFunctions_4_3_Core* gl, const QVector<EffectOption>& chain,
                       const QSize& rendererSize, unsigned int inputTexture, const QSize& inputSize)
{
    RunResult result;
    Pipeline pipeline;
    pipeline.setCatalog(scanDefaultDirectories());
    pipeline.setRendererSize(rendererSize);
    pipeline.setFullscreen(true);
    if (!pipeline.setChain(chain)) {
        result.errors = pipeline.errors();
        return result;
    }

    for (int frame = 0; frame < 3; ++frame) {
        if (!pipeline.render(gl, inputTexture, inputSize)) {
            result.errors = pipeline.errors();
            pipeline.release();
            return result;
        }
        gl->glFinish();
        pipeline.pollTimings();
    }

    result.ok = true;
    result.syncTiming = pipeline.synchronousTiming();
    result.outputSize = pipeline.outputSize();
    result.stages = pipeline.stages();
    result.timings = pipeline.lastTimings();
    result.image = readback(gl, pipeline.outputTexture(), pipeline.outputSize());
    result.errors = pipeline.errors();
    pipeline.release();
    return result;
}

QVector<EffectOption> parseChain(const QString& text, const QSizeF& scale)
{
    QVector<EffectOption> chain;
    for (const QString& part : text.split(QLatin1Char(','))) {
        const QString name = part.trimmed();
        if (name.isEmpty()) {
            continue;
        }
        EffectOption option;
        option.name = name;
        option.scale = scale;
        chain.append(option);
    }
    return chain;
}

void printRun(RunResult& result)
{
    for (const EffectStage& stage : result.stages) {
        out() << "[stage] " << QString(stage.name).leftJustified(18)
              << " " << sizeText(stage.inputSize) << " -> " << sizeText(stage.outputSize)
              << "  (" << stage.passCount << " pass" << (stage.injected ? ", 自动追加" : "") << ")\n";
    }
    if (result.timings.isEmpty()) {
        out() << "[timing] (GL_TIME_ELAPSED 不可用或尚未采集)\n";
    } else {
        if (result.syncTiming) {
            out() << "[timing] 说明: 软件渲染器下 GL 查询时间戳无法归属通道，此处为逐通道 glFinish 实测\n";
        }
        for (const EffectPassTiming& timing : result.timings) {
            out() << "[timing] " << QString(timing.effect).leftJustified(18) << " pass "
                  << timing.pass << ": " << QString::number(timing.ms, 'f', 3) << " ms\n";
        }
    }
}

int doRun(QOpenGLFunctions_4_3_Core* gl, const Options& options)
{
    const QSize inputSize(640, 360);
    const QImage inputImage = makeInputImage(inputSize.width(), inputSize.height());
    const unsigned int inputTexture = uploadTexture(gl, inputImage);

    QVector<EffectOption> chain = parseChain(options.chain, options.scale);
    if (chain.isEmpty()) {
        out() << "错误: --run 需要效果链，例如 --run \"Bilinear,CAS/CAS\"\n";
        out().flush();
        return 1;
    }

    out() << "[input] 合成渐变图 " << sizeText(inputSize) << ", 渲染区 " << sizeText(options.size)
          << ", 配方倍率 " << QString::number(options.scale.width(), 'g', 4) << "x"
          << QString::number(options.scale.height(), 'g', 4) << "\n";
    out() << "[gl] " << reinterpret_cast<const char*>(gl->glGetString(GL_RENDERER)) << " / "
          << reinterpret_cast<const char*>(gl->glGetString(GL_VERSION)) << "\n";

    RunResult baseline = executeChain(gl, chain, options.size, inputTexture, inputSize);
    if (!baseline.ok) {
        out() << "错误: 效果链执行失败\n";
        for (const QString& error : baseline.errors) {
            out() << error << "\n";
        }
        out().flush();
        gl->glDeleteTextures(1, &inputTexture);
        return 1;
    }

    RunResult selected = baseline;
    bool haveSecond = false;
    RunResult altered;

    if (!options.paramsEffect.isEmpty()) {
        if (options.sets.isEmpty()) {
            out() << "错误: --params 需要至少一个 --set k=v\n";
            out().flush();
        }
        QVector<EffectOption> modified = chain;
        bool applied = false;
        for (EffectOption& option : modified) {
            if (option.name.compare(options.paramsEffect, Qt::CaseInsensitive) == 0) {
                for (const auto& set : options.sets) {
                    option.parameters.insert(set.first, set.second);
                    out() << "[params] " << option.name << " " << set.first << " = " << set.second << "\n";
                }
                applied = true;
            }
        }
        if (!applied) {
            out() << "错误: 效果链中没有 '" << options.paramsEffect << "'\n";
            out().flush();
        } else {
            altered = executeChain(gl, modified, options.size, inputTexture, inputSize);
            if (!altered.ok) {
                out() << "错误: 带参数的效果链执行失败\n";
                for (const QString& error : altered.errors) {
                    out() << error << "\n";
                }
                out().flush();
                gl->glDeleteTextures(1, &inputTexture);
                return 1;
            }
            selected = altered;
            haveSecond = true;
        }
    }

    printRun(selected);

    if (haveSecond) {
        if (baseline.image.size() != altered.image.size()) {
            out() << "[diff] 尺寸不一致，无法比较\n";
        } else {
            qint64 different = 0;
            qint64 total = static_cast<qint64>(baseline.image.width()) * baseline.image.height();
            double sumAbs = 0.0;
            int maxDiff = 0;
            for (int y = 0; y < baseline.image.height(); ++y) {
                const uchar* a = baseline.image.constScanLine(y);
                const uchar* b = altered.image.constScanLine(y);
                for (int x = 0; x < baseline.image.width(); ++x) {
                    int pixelDiff = 0;
                    for (int c = 0; c < 4; ++c) {
                        const int delta = std::abs(static_cast<int>(a[x * 4 + c]) - static_cast<int>(b[x * 4 + c]));
                        pixelDiff = qMax(pixelDiff, delta);
                        sumAbs += delta;
                    }
                    if (pixelDiff > 0) {
                        ++different;
                    }
                    maxDiff = qMax(maxDiff, pixelDiff);
                }
            }
            const double ratio = total > 0 ? (100.0 * static_cast<double>(different) / static_cast<double>(total)) : 0.0;
            out() << "[diff] 差异像素 " << different << " / " << total << " = "
                  << QString::number(ratio, 'f', 4) << "%, 最大通道差 " << maxDiff
                  << ", 平均绝对差 " << QString::number(sumAbs / (total * 4), 'f', 4) << "\n";
        }
    }

    if (!options.outPath.isEmpty()) {
        const QFileInfo info(options.outPath);
        QDir().mkpath(info.absolutePath());
        if (selected.image.save(info.absoluteFilePath(), "PNG")) {
            out() << "[out] " << info.absoluteFilePath() << " " << sizeText(selected.image.size()) << "\n";
        } else {
            out() << "错误: 无法写入 " << info.absoluteFilePath() << "\n";
        }
    }

    gl->glDeleteTextures(1, &inputTexture);
    out().flush();
    return 0;
}

} // namespace

int main(int argc, char** argv)
{
    QGuiApplication app(argc, argv);

    Options options;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        auto next = [&](QString* value) {
            if (i + 1 >= argc) {
                return false;
            }
            *value = QString::fromLocal8Bit(argv[++i]);
            return true;
        };

        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            usage();
            return 0;
        }
        if (arg == QLatin1String("--list")) {
            options.list = true;
            if (i + 1 < argc && !QString::fromLocal8Bit(argv[i + 1]).startsWith(QLatin1String("--"))) {
                options.listDir = QString::fromLocal8Bit(argv[++i]);
            }
            continue;
        }
        if (arg == QLatin1String("--check")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --check 需要效果名\n";
                out().flush();
                return 2;
            }
            options.check = value;
            continue;
        }
        if (arg == QLatin1String("--run")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --run 需要效果链\n";
                out().flush();
                return 2;
            }
            options.run = true;
            options.chain = value;
            continue;
        }
        if (arg == QLatin1String("--size")) {
            QString value;
            if (!next(&value) || !parseSize(value, &options.size)) {
                out() << "错误: --size 需要 WxH\n";
                out().flush();
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--out")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --out 需要路径\n";
                out().flush();
                return 2;
            }
            options.outPath = value;
            continue;
        }
        if (arg == QLatin1String("--scale")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --scale 需要倍率（例如 2 或 2x1.5）\n";
                out().flush();
                return 2;
            }
            const QStringList parts = value.split(QLatin1Char('x'));
            bool okX = false;
            const double scaleX = parts.at(0).toDouble(&okX);
            double scaleY = scaleX;
            bool okY = true;
            if (parts.size() > 1) {
                scaleY = parts.at(1).toDouble(&okY);
            }
            if (!okX || !okY || scaleX <= 0.0 || scaleY <= 0.0) {
                out() << "错误: --scale 的倍率必须为正数\n";
                out().flush();
                return 2;
            }
            options.scale = QSizeF(scaleX, scaleY);
            options.hasScale = true;
            continue;
        }
        if (arg == QLatin1String("--params")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --params 需要效果名\n";
                out().flush();
                return 2;
            }
            options.paramsEffect = value;
            continue;
        }
        if (arg == QLatin1String("--set")) {
            QString value;
            if (!next(&value)) {
                out() << "错误: --set 需要 k=v\n";
                out().flush();
                return 2;
            }
            const int equal = value.indexOf(QLatin1Char('='));
            if (equal <= 0) {
                out() << "错误: --set 需要 k=v 形式\n";
                out().flush();
                return 2;
            }
            bool ok = false;
            const double parsed = value.mid(equal + 1).toDouble(&ok);
            if (!ok) {
                out() << "错误: --set 的值必须是数字\n";
                out().flush();
                return 2;
            }
            options.sets.append(qMakePair(value.left(equal).trimmed(), parsed));
            continue;
        }

        out() << "错误: 未知参数 " << arg << "\n";
        usage();
        return 2;
    }

    if (options.list) {
        return doList(options);
    }

    QOpenGLContext context;
    QOffscreenSurface surface;
    QOpenGLFunctions_4_3_Core* gl = nullptr;
    if (!createContext(&context, &surface, &gl)) {
        return 3;
    }

    int rc = 0;
    if (!options.check.isEmpty()) {
        rc = doCheck(gl, options);
    } else if (options.run) {
        rc = doRun(gl, options);
    } else {
        usage();
        rc = 2;
    }

    context.doneCurrent();
    return rc;
}
