#include "screenshot.h"

#include <QColor>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QStandardPaths>
#include <QStringList>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

int g_fails = 0;

void check(bool ok, const QString& what, const QString& detail)
{
    std::printf("%s  %-58s %s\n", ok ? "PASS" : "FAIL", what.toUtf8().constData(),
                detail.toUtf8().constData());
    std::fflush(stdout);
    if (!ok) {
        ++g_fails;
    }
}

void info(const QString& what, const QString& detail)
{
    std::printf("INFO  %-58s %s\n", what.toUtf8().constData(), detail.toUtf8().constData());
    std::fflush(stdout);
}

void checkExpand(const QString& tmpl, const QString& title, const QString& process,
                 const QDateTime& now, const QString& expected, const QString& what)
{
    const QString actual = ws::Screenshot::expandTemplate(tmpl, title, process, now);
    check(actual == expected,
          what, QStringLiteral("模板=\"%1\" -> \"%2\"%3")
                    .arg(tmpl, actual,
                         actual == expected ? QString()
                                            : QStringLiteral("（期望 \"%1\"）").arg(expected)));
}

QString pad2(int value)
{
    return QStringLiteral("%1").arg(value, 2, 10, QLatin1Char('0'));
}

//! 按码点（而非 UTF-16 单元）截断，避免把代理对劈成半个字符。
QString leftCodePoints(const QString& text, int count)
{
    if (count <= 0) {
        return text;
    }
    int taken = 0;
    for (int i = 0; i < text.size(); ++i) {
        if (text.at(i).isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
            ++i;
        }
        if (++taken == count) {
            return text.left(i + 1);
        }
    }
    return text;
}

} // namespace

namespace ws {

QString Screenshot::defaultTemplate()
{
    return QStringLiteral("%PN:20%");
}

QString Screenshot::expandTemplate(const QString& tmpl, const QString& windowTitle,
                                   const QString& processName, const QDateTime& now)
{
    const QString pattern = tmpl.isEmpty() ? defaultTemplate() : tmpl;
    const QDateTime local = now.isValid() ? now.toLocalTime() : QDateTime::currentDateTime();
    const QDate date = local.date();
    const QTime time = local.time();

    const QString title = windowTitle.trimmed();
    const QString process = processName.trimmed();
    const QString titleValue = title.isEmpty() ? QStringLiteral("[Empty]") : title;
    const QString processValue = process.isEmpty() ? QStringLiteral("[Unknown]") : process;

    const QString year = QString::number(date.year());
    const QString shortYear = year.size() > 2 ? year.right(2) : year;
    const QString month = pad2(date.month());
    const QString day = pad2(date.day());
    const QString hour = pad2(time.hour());
    const QString minute = pad2(time.minute());
    const QString secondText = pad2(time.second());
    const QString milli = QStringLiteral("%1").arg(time.msec(), 3, 10, QLatin1Char('0'));

    QString out;
    out.reserve(pattern.size() + 64);
    const int n = pattern.size();
    int i = 0;
    while (i < n) {
        const QChar ch = pattern.at(i);
        // \% -> 字面量 %
        if (ch == QLatin1Char('\\') && i + 1 < n && pattern.at(i + 1) == QLatin1Char('%')) {
            out += QLatin1Char('%');
            i += 2;
            continue;
        }
        if (ch != QLatin1Char('%') || i + 2 >= n) {
            out += ch;
            ++i;
            continue;
        }
        const QChar next1 = pattern.at(i + 1);
        const QChar next2 = pattern.at(i + 2);
        if (next2 == QLatin1Char('%')) {
            bool matched = true;
            switch (next1.unicode()) {
            case u'Y':
                out += year;
                break;
            case u'y':
                out += shortYear;
                break;
            case u'm':
                out += month;
                break;
            case u'D':
                out += day;
                break;
            case u'H':
                out += hour;
                break;
            case u'M':
                out += minute;
                break;
            case u'S':
                out += secondText;
                break;
            default:
                matched = false;
                break;
            }
            if (matched) {
                i += 3;
                continue;
            }
            out += ch;
            ++i;
            continue;
        }
        if (i + 3 < n) {
            const QChar next3 = pattern.at(i + 3);
            if (next1 == QLatin1Char('M') && next2 == QLatin1Char('S')
                && next3 == QLatin1Char('%')) {
                out += milli;
                i += 4;
                continue;
            }
            const bool isTitle = next1 == QLatin1Char('W') && next2 == QLatin1Char('T');
            const bool isProcess = next1 == QLatin1Char('P') && next2 == QLatin1Char('N');
            if (isTitle || isProcess) {
                const QString& value = isTitle ? titleValue : processValue;
                if (next3 == QLatin1Char('%')) {
                    out += value;
                    i += 4;
                    continue;
                }
                if (next3 == QLatin1Char(':')) {
                    int limit = 0;
                    int digits = 0;
                    int j = i + 4;
                    while (j < n && pattern.at(j).isDigit() && digits < 4) {
                        limit = limit * 10 + pattern.at(j).unicode() - u'0';
                        ++j;
                        ++digits;
                    }
                    if (digits > 0 && j < n && pattern.at(j) == QLatin1Char('%')) {
                        out += leftCodePoints(value, limit);
                        i = j + 1;
                        continue;
                    }
                }
            }
        }
        // 未识别的标记：保留字面量 %，继续逐字符扫描（与 Magpie 行为一致）。
        out += ch;
        ++i;
    }
    return out;
}

QString Screenshot::sanitize(const QString& name)
{
    QString out;
    out.reserve(name.size());
    for (const QChar ch : name) {
        const ushort code = ch.unicode();
        if (code < 0x20 || code == 0x7f) {
            out += QLatin1Char('_');
            continue;
        }
        switch (code) {
        case u'<':
        case u'>':
        case u':':
        case u'"':
        case u'/':
        case u'\\':
        case u'|':
        case u'?':
        case u'*':
            out += QLatin1Char('_');
            break;
        default:
            out += ch;
            break;
        }
    }
    return out.trimmed();
}

QString Screenshot::defaultDirectory()
{
    QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
    if (pictures.trimmed().isEmpty()) {
        pictures = QDir::homePath() + QStringLiteral("/Pictures");
    }
    return QDir(pictures).absoluteFilePath(QStringLiteral("windowScaling"));
}

QString Screenshot::fallbackDirectory()
{
    // WSCALING_SCREENSHOT_FALLBACK_DIR 用于自检/CI（沙箱里 ~/.config 可能不可写）。
    const QString override = qEnvironmentVariable("WSCALING_SCREENSHOT_FALLBACK_DIR").trimmed();
    if (!override.isEmpty()) {
        return QDir(override).absolutePath();
    }
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.config");
    }
    return QDir(base).absoluteFilePath(QStringLiteral("windowScaling"));
}

QString Screenshot::uniquePath(const QString& directory, const QString& baseName)
{
    const QDir dir(directory);
    QString path = dir.absoluteFilePath(baseName + QStringLiteral(".png"));
    if (!QFileInfo::exists(path)) {
        return path;
    }
    for (int index = 1; index < 10000; ++index) {
        path = dir.absoluteFilePath(QStringLiteral("%1-%2.png").arg(baseName).arg(index));
        if (!QFileInfo::exists(path)) {
            return path;
        }
    }
    return path;
}

ScreenshotResult Screenshot::save(const QImage& finalFrame, const QString& dir,
                                  const QString& filenameTemplate, const QString& windowTitle,
                                  const QString& processName)
{
    ScreenshotResult result;
    if (finalFrame.isNull()) {
        result.error = QStringLiteral("最终帧为空（finalFrame.isNull()）");
        return result;
    }

    const auto ensureDirectory = [](const QString& path) {
        if (path.isEmpty()) {
            return false;
        }
        if (!QDir().mkpath(path)) {
            return false;
        }
        const QFileInfo info(path);
        return info.isDir() && info.isWritable();
    };

    QString wanted = dir.trimmed();
    if (wanted.startsWith(QStringLiteral("~/"))) {
        wanted = QDir::homePath() + wanted.mid(1);
    }
    if (wanted.isEmpty()) {
        wanted = defaultDirectory();
    } else {
        wanted = QDir(wanted).absolutePath();
    }

    if (!ensureDirectory(wanted)) {
        const QString fallback = fallbackDirectory();
        result.usedFallbackDir = true;
        result.note = QStringLiteral("截图目录 %1 不可写，已回落到配置目录 %2").arg(wanted, fallback);
        if (!ensureDirectory(fallback)) {
            result.error = QStringLiteral("截图目录不可写：%1（回落目录 %2 也不可写）")
                                .arg(wanted, fallback);
            return result;
        }
        wanted = fallback;
    }

    QString base = sanitize(expandTemplate(filenameTemplate, windowTitle, processName,
                                           QDateTime::currentDateTime()));
    if (base.isEmpty()) {
        result.error = QStringLiteral("模板展开后文件名为空");
        return result;
    }
    const QString path = uniquePath(wanted, base);
    if (!finalFrame.save(path, "PNG")) {
        result.error = QStringLiteral("QImage::save 失败：%1").arg(path);
        return result;
    }
    result.path = path;
    result.directory = wanted;
    return result;
}

bool Screenshot::saveDds(const QImage& image, const QString& path)
{
    if (image.isNull() || path.isEmpty()) {
        return false;
    }
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    const quint32 w = static_cast<quint32>(rgba.width());
    const quint32 h = static_cast<quint32>(rgba.height());
    if (w == 0 || h == 0) {
        return false;
    }

    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        return false;
    }
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }

    char header[128];
    std::memset(header, 0, sizeof(header));
    std::memcpy(header, "DDS ", 4);
    auto put32 = [&header](int off, quint32 val) {
        std::memcpy(header + off, &val, sizeof(val));
    };
    put32(4, 124);                // dwSize
    put32(8, 0x0000100Fu);        // DDSD_CAPS | HEIGHT | WIDTH | PIXELFORMAT | PITCH
    put32(12, h);
    put32(16, w);
    put32(20, w * 4u);            // dwPitchOrLinearSize
    put32(76, 32);                // ddspf.dwSize
    put32(80, 0x00000041u);       // DDPF_RGB | DDPF_ALPHAPIXELS
    put32(88, 32);                // dwRGBBitCount
    put32(92, 0x000000FFu);       // R mask
    put32(96, 0x0000FF00u);       // G mask
    put32(100, 0x00FF0000u);      // B mask
    put32(104, 0xFF000000u);      // A mask
    put32(108, 0x00001000u);      // DDSCAPS_TEXTURE

    if (file.write(header, sizeof(header)) != sizeof(header)) {
        return false;
    }
    for (int y = 0; y < rgba.height(); ++y) {
        const qint64 rowBytes = static_cast<qint64>(w) * 4;
        if (file.write(reinterpret_cast<const char*>(rgba.constScanLine(y)), rowBytes) != rowBytes) {
            return false;
        }
    }
    return true;
}

int Screenshot::selfTest(const QString& outputDir)
{
    g_fails = 0;
    const QDateTime fixed(QDate(2026, 10, 18), QTime(13, 5, 9, 42));
    const QString title = QStringLiteral("魔法使之夜 - Chapter 1");
    const QString process = QStringLiteral("galgame");

    // ---- 1. 时间标记 ----
    checkExpand(QStringLiteral("%Y%-%m%-%D%_%H%-%M%-%S%-%MS%"), title, process, fixed,
                QStringLiteral("2026-10-18_13-05-09-042"), "时间标记（年-月-日_时-分-秒-毫秒）");
    checkExpand(QStringLiteral("%y%"), title, process, fixed, QStringLiteral("26"), "两位年份 %y%");
    checkExpand(QStringLiteral("Shot_%Y%%m%%D%_%H%%M%%S%"), title, process, fixed,
                QStringLiteral("Shot_20261018_130509"), "无分隔符连写 Shot_%Y%%m%%D%_...");
    checkExpand(QStringLiteral("%H%:%M%:%S%"), title, process, fixed,
                QStringLiteral("13:05:09"), "时间标记冒号分隔（写入前会被替换）");

    // ---- 2. 窗口标题 / 进程名 ----
    checkExpand(QStringLiteral("%WT%"), title, process, fixed, title, "%WT% 完整窗口标题");
    checkExpand(QStringLiteral("%WT:5%"), title, process, fixed, title.left(5),
                "%WT:5% 截断到 5 个字符");
    checkExpand(QStringLiteral("%PN%"), title, process, fixed, process, "%PN% 进程名");
    checkExpand(QStringLiteral("%PN:3%"), title, process, fixed, QStringLiteral("gal"),
                "%PN:3% 截断到 3 个字符");
    checkExpand(QString(), title, process, fixed, leftCodePoints(process, 20),
                "空模板 -> 缺省 %PN:20%");
    checkExpand(QStringLiteral("%PN:20%"), title, QStringLiteral("a-very-long-process-name-exceeding"),
                fixed, QStringLiteral("a-very-long-process-"),
                "%PN:20% 截断长进程名（20 字符）");
    checkExpand(QStringLiteral("%WT%"), QString(), process, fixed, QStringLiteral("[Empty]"),
                "空窗口标题 -> [Empty]（Magpie 语义）");
    checkExpand(QStringLiteral("%PN%"), title, QString(), fixed, QStringLiteral("[Unknown]"),
                "空进程名 -> [Unknown]（Magpie 语义）");

    // ---- 3. 码点截断 ----
    checkExpand(QStringLiteral("%WT:3%"), QStringLiteral("こんにちは世界"), process, fixed,
                QStringLiteral("こんに"), "%WT:3% 截断多字节文本（按码点而非字节）");
    checkExpand(QStringLiteral("%WT:2%"), QStringLiteral("😀😀😀"), process, fixed,
                QStringLiteral("😀😀"), "%WT:2% 截断 emoji（不劈开代理对）");

    // ---- 4. 转义与未知标记 ----
    checkExpand(QStringLiteral("100\%done"), title, process, fixed, QStringLiteral("100%done"),
                "\\% 转义为字面量 %");
    checkExpand(QStringLiteral("%X%"), title, process, fixed, QStringLiteral("%X%"),
                "未识别标记 %X% 原样保留");
    checkExpand(QStringLiteral("%WT"), title, process, fixed, QStringLiteral("%WT"),
                "不完整标记 %WT 原样保留");

    // ---- 5. 非法字符 ----
    {
        const QString dirty = QStringLiteral("a/b\\c:d*e?f\"g<h>i|j");
        const QString cleaned = sanitize(dirty);
        check(cleaned == QStringLiteral("a_b_c_d_e_f_g_h_i_j"), "sanitize 非法字符 -> '_'",
              QStringLiteral("\"%1\" -> \"%2\"").arg(dirty, cleaned));
        const QString expanded = sanitize(expandTemplate(
            QStringLiteral("%WT%"), QStringLiteral("魔法使/之夜:v2"), process, fixed));
        check(expanded == QStringLiteral("魔法使_之夜_v2"),
              "展开后的标题里非法字符也被替换", QStringLiteral("\"%1\"").arg(expanded));
    }

    // ---- 6. 目录 ----
    info(QStringLiteral("缺省目录"), defaultDirectory());
    info(QStringLiteral("回落目录"), fallbackDirectory());
    check(!defaultDirectory().isEmpty() && defaultDirectory().endsWith(QStringLiteral("windowScaling")),
          "缺省目录以 windowScaling 结尾", defaultDirectory());
    check(!fallbackDirectory().isEmpty()
              && fallbackDirectory().contains(QStringLiteral("windowScaling")),
          "回落目录指向配置目录", fallbackDirectory());

    QString outDir = outputDir.trimmed();
    if (outDir.isEmpty()) {
        outDir = QDir::tempPath() + QStringLiteral("/ws-screenshot-selftest");
    }
    if (!QDir().mkpath(outDir)) {
        std::printf("FAIL  无法创建自检输出目录 %s\n", outDir.toUtf8().constData());
        return 1;
    }
    const QDir dir(outDir);
    // 清理上一轮留下的同名文件，保证去重结果可复现。
    for (const QString& pattern : {QStringLiteral("selftest-dedup*.png"),
                                   QStringLiteral("selftest-%1*.png")
                                       .arg(fixed.toString(QStringLiteral("yyyyMMdd")))}) {
        for (const QFileInfo& stale : dir.entryInfoList({pattern}, QDir::Files)) {
            QFile::remove(stale.absoluteFilePath());
        }
    }

    // ---- 7. 重名去重 ----
    {
        QImage frame(64, 36, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::darkBlue);
        QStringList produced;
        QStringList expect;
        for (int i = 0; i < 3; ++i) {
            const ScreenshotResult r = save(frame, outDir, QStringLiteral("selftest-dedup"),
                                            title, process);
            produced << QFileInfo(r.path).fileName();
            expect << QStringLiteral("selftest-dedup%1.png")
                          .arg(i == 0 ? QString() : QStringLiteral("-%1").arg(i));
        }
        check(produced == expect, "重名自动追加 -1 / -2（连续保存 3 次）",
              produced.join(QStringLiteral(", ")));
    }

    // ---- 8. 真实 PNG 落盘与尺寸 ----
    {
        QImage frame(640, 360, QImage::Format_ARGB32_Premultiplied);
        for (int y = 0; y < frame.height(); ++y) {
            for (int x = 0; x < frame.width(); ++x) {
                frame.setPixelColor(x, y, QColor(x * 255 / frame.width(),
                                                 y * 255 / frame.height(), 160, 255));
            }
        }
        const ScreenshotResult r = save(frame, outDir,
                                        QStringLiteral("%PN:20%_%Y%%m%%D%_%H%%M%%S%_%MS%"), title,
                                        process);
        QImageReader reader(r.path);
        const QSize size = reader.size();
        check(r.ok() && QFileInfo::exists(r.path) && size == QSize(640, 360)
                  && QFileInfo(r.path).size() > 0,
              "真实 PNG 落盘（模板 + 尺寸回读）",
              QStringLiteral("%1 尺寸=%2x%3 %4 字节")
                  .arg(r.path)
                  .arg(size.width())
                  .arg(size.height())
                  .arg(QFileInfo(r.path).size()));
        info(QStringLiteral("生成的 PNG"), r.path);
    }

    // ---- 9. 目录不可写 -> 回落配置目录（并在返回值里说明） ----
    // 回落目录用 WSCALING_SCREENSHOT_FALLBACK_DIR 指到本次自检目录：真机 ~/.config 可写，
    // 但 agent/CI 沙箱常常只允许写工作区，写死 ~/.config 会让这条用例无法判真伪。
    {
        const QString fallbackDir = dir.absoluteFilePath(QStringLiteral("fallback"));
        const QByteArray previous = qgetenv("WSCALING_SCREENSHOT_FALLBACK_DIR");
        qputenv("WSCALING_SCREENSHOT_FALLBACK_DIR", fallbackDir.toUtf8());
        QImage frame(32, 18, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::darkGreen);
        const ScreenshotResult r = save(frame, QStringLiteral("/proc/ws-screenshot-selftest"),
                                        QStringLiteral("selftest-fallback"), title, process);
        check(r.ok() && r.usedFallbackDir && !r.note.isEmpty()
                  && r.directory == fallbackDirectory() && QFileInfo::exists(r.path),
              "目录不可写 -> 回落配置目录并在返回值里说明",
              QStringLiteral("dir=%1 note=%2 err=%3").arg(r.directory, r.note, r.error));
        if (!r.path.isEmpty()) {
            QFile::remove(r.path);
        }
        if (previous.isEmpty()) {
            qunsetenv("WSCALING_SCREENSHOT_FALLBACK_DIR");
        } else {
            qputenv("WSCALING_SCREENSHOT_FALLBACK_DIR", previous);
        }
    }

    // ---- 10. 空帧 ----
    {
        const ScreenshotResult r = save(QImage(), outDir, QStringLiteral("x"), title, process);
        check(!r.ok() && !r.error.isEmpty(), "空帧 -> 返回错误串",
              QStringLiteral("err=%1").arg(r.error));
    }

    std::printf("\n%s screenshot selftest: %d 项失败\n",
                g_fails ? "VERDICT: FAIL" : "VERDICT: PASS", g_fails);
    std::fflush(stdout);
    return g_fails;
}

} // namespace ws

namespace {

//! WSCALING_SCREENSHOT_SELFTEST=<dir> 或 --screenshot-selftest <dir> 时，
//! 在 QCoreApplication 构造完成后跑截图自检并退出（不需要改 CMake / 宿主）。
void screenshotSelftestHook()
{
    static bool ran = false;
    if (ran) {
        return;
    }
    ran = true;
    const QStringList args = QCoreApplication::arguments();
    QString dir = qEnvironmentVariable("WSCALING_SCREENSHOT_SELFTEST").trimmed();
    bool requested = !dir.isEmpty();
    for (int i = 0; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--screenshot-selftest")) {
            requested = true;
            if (i + 1 < args.size()) {
                dir = args.at(i + 1);
            }
            break;
        }
    }
    if (!requested) {
        return;
    }
    if (dir == QLatin1String("1")) {
        dir.clear();
    }
    std::printf("screenshot selftest\n");
    std::fflush(stdout);
    std::exit(ws::Screenshot::selfTest(dir) == 0 ? 0 : 1);
}

} // namespace

Q_COREAPP_STARTUP_FUNCTION(screenshotSelftestHook)
