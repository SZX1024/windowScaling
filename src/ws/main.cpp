// ws：windowScaling v0.4 的第一个"能对真游戏用"的放大宿主。
//   捕获（XDamage 门控）-> magpiefx 效果链 -> 等比/整数 Fit 呈现 + HUD。
// 用法：
//   ws [--window <id|标题片段>] [--chain "Bilinear,CAS/CAS"] [--set "CAS/CAS.sharpness=0.8"]...
//      [--hud on|off] [--no-damage] [--seconds N] [--list] [--selftest] [--dump-config]

#include "config.h"
#include "host_app.h"
#include "x11_source.h"

#include <QApplication>
#include <QCoreApplication>
#include <QSurfaceFormat>
#include <QStringList>

#include <cstdio>
#include <cstring>

namespace {

void usage()
{
    std::printf(
        "用法: ws [选项]\n"
        "  --window <id|标题片段>   指定目标窗（缺省自动挑活动/面积最大的可用窗口）\n"
        "  --chain \"A,B\"          覆盖默认效果链（如 \"Bilinear,CAS/CAS\"）\n"
        "  --set \"效果.参数=值\"    覆盖参数，可重复（如 \"CAS/CAS.sharpness=0.8\"）\n"
        "  --hud on|off            初始 HUD 开关（缺省 on）\n"
        "  --no-damage             关闭 XDamage 门控，回退定时抓取\n"
        "  --seconds N             运行 N 秒后自动退出\n"
        "  --list                  列出可捕获窗口\n"
        "  --selftest              自建测试窗跑 3 秒自检\n"
        "  --dump-config           打印生效配置并退出\n"
        "热键: Esc 退出  F1 HUD  F2 循环缩放模式  F3 等比/整数\n");
    std::fflush(stdout);
}

bool parseOnOff(const QString& text, bool* value)
{
    const QString lower = text.trimmed().toLower();
    if (lower == QLatin1String("on") || lower == QLatin1String("1")
        || lower == QLatin1String("true")) {
        *value = true;
        return true;
    }
    if (lower == QLatin1String("off") || lower == QLatin1String("0")
        || lower == QLatin1String("false")) {
        *value = false;
        return true;
    }
    return false;
}

} // namespace

int main(int argc, char** argv)
{
    // Qt(XCB) 也需要 XAUTHORITY；KWin/Wayland 会话里它常不在环境变量中。
    ensureXAuthority();

    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGL);
    format.setVersion(4, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("ws"));
    app.setApplicationDisplayName(QStringLiteral("windowScaling ws"));
    ws::installSignalHandlers();

    ws::Options options;
    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString arg = args.at(i);
        auto next = [&](QString* value) {
            if (i + 1 >= args.size()) {
                return false;
            }
            *value = args.at(++i);
            return true;
        };

        if (arg == QLatin1String("--help") || arg == QLatin1String("-h")) {
            usage();
            return 0;
        }
        if (arg == QLatin1String("--list")) {
            options.list = true;
            continue;
        }
        if (arg == QLatin1String("--selftest")) {
            options.selftest = true;
            continue;
        }
        if (arg == QLatin1String("--dump-config")) {
            options.dumpConfig = true;
            continue;
        }
        if (arg == QLatin1String("--no-damage")) {
            options.noDamage = true;
            continue;
        }
        if (arg == QLatin1String("--window")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --window 需要参数\n");
                return 2;
            }
            options.window = value;
            continue;
        }
        if (arg == QLatin1String("--chain")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --chain 需要参数\n");
                return 2;
            }
            options.chain = value;
            continue;
        }
        if (arg == QLatin1String("--set")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --set 需要参数\n");
                return 2;
            }
            options.sets.append(value);
            continue;
        }
        if (arg == QLatin1String("--hud")) {
            QString value;
            if (!next(&value) || !parseOnOff(value, &options.hud)) {
                std::fprintf(stderr, "ws: --hud 只接受 on/off\n");
                return 2;
            }
            continue;
        }
        if (arg == QLatin1String("--seconds")) {
            QString value;
            bool ok = false;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --seconds 需要秒数\n");
                return 2;
            }
            options.seconds = value.toInt(&ok);
            if (!ok || options.seconds <= 0) {
                std::fprintf(stderr, "ws: --seconds 必须是正整数\n");
                return 2;
            }
            continue;
        }

        std::fprintf(stderr, "ws: 未知参数 %s\n", arg.toUtf8().constData());
        usage();
        return 2;
    }

    ws::Config config;
    QString configError;
    ws::loadConfig(&config, &configError);
    if (!configError.isEmpty()) {
        std::fprintf(stderr, "ws: %s\n", configError.toUtf8().constData());
    }

    if (!options.chain.isEmpty()) {
        QVector<ws::ChainEntry> chain;
        QString error;
        if (!ws::parseChainList(options.chain, &chain, &error)) {
            std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
            return 2;
        }
        config.chain = chain;
    }

    for (const QString& set : options.sets) {
        QString error;
        if (!ws::applyParameterSet(set, &config.chain, &error)) {
            std::fprintf(stderr, "ws: --set %s：%s\n", set.toUtf8().constData(),
                         error.toUtf8().constData());
        }
        for (ws::Mode& mode : config.modes) {
            QString modeError;
            ws::applyParameterSet(set, &mode.chain, &modeError);
        }
    }

    if (options.dumpConfig) {
        std::printf("%s", ws::configToJson(config).toUtf8().constData());
        std::fflush(stdout);
        return 0;
    }
    if (options.list) {
        return ws::runList();
    }
    return options.selftest ? ws::runSelftest(options, config) : ws::runScaling(options, config);
}
