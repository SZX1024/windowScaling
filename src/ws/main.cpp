// ws：windowScaling v0.4 的放大宿主 + Magpie 风格界面。
//   捕获（XDamage 门控）-> magpiefx 效果链 -> 等比/整数 Fit 呈现 + HUD。
// 用法：
//   ws                                   不带参数启动主窗口（配置/托盘/放大会话）
//   ws --tray                            直接驻留托盘（不显示主窗口）
//   ws --scale [--window <id|标题片段>]  直接放大（原 CLI 行为）
//   ws --ui-smoke <目录>                 自动化验收：5 个页面 grab() 存 PNG
//   ws [--window ...] [--chain "Bilinear,CAS/CAS"] [--set "CAS/CAS.sharpness=0.8"]...
//      [--hud on|off] [--no-damage] [--seconds N] [--list] [--selftest] [--dump-config]

#include "config.h"
#include "core/settings/settings.h"
#include "host_app.h"
#include "state_guard.h"
#include "ui/main_window.h"
#include "ui/ui_smoke.h"
#include "x11_source.h"

#include <QApplication>
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSurfaceFormat>
#include <QStringList>
#include <QTimer>

#include <cstdio>
#include <cstring>

namespace {

void usage()
{
    std::printf(
        "用法: ws [选项]\n"
        "  不带参数                启动 Magpie 风格主窗口\n"
        "  --tray                 直接驻留托盘\n"
        "  --scale                直接放大（配合 --window，缺省全屏）\n"
        "  --windowed             以窗口化模式放大（GAP-002；普通带边框可缩放窗口）\n"
        "  --p1-selftest          GAP-002/003 自动化验收（窗口化几何 + 裁剪抓帧/映射）\n"
        "  --input=auto|portal|synthetic  输入后端（缺省 auto：portal EIS 优先，失败回退合成事件）\n"
        "  --input-selftest       虚拟光标累积/热区/坐标映射/auto 回退（离线）\n"
        "  --eis-selftest         portal ConnectToEIS 端到端探测（会弹系统授权框，需点【允许】）\n"
        "  --input-trace          每 30 次搬指针打印一行「期望/实测/残差」（验证点得准不准）\n"
        "  --crash-selftest       故意 SIGSEGV：验证崩溃处理器只写标记并 _exit(139)（不碰 Xlib）\n"
        "  --ui-smoke <目录>      把 5 个页面 grab() 存成 PNG 后退出（验收用）\n"
        "  --window <id|标题片段>   指定目标窗（缺省自动挑活动/面积最大的可用窗口）\n"
        "  --chain \"A,B\"          覆盖默认效果链（如 \"Bilinear,CAS/CAS\"）\n"
        "  --set \"效果.参数=值\"    覆盖参数，可重复（如 \"CAS/CAS.sharpness=0.8\"）\n"
        "  --hud on|off            初始 HUD 开关（缺省 on）\n"
        "  --no-damage             关闭 XDamage 门控，回退定时抓取\n"
        "  --seconds N             运行 N 秒后自动退出\n"
        "  --list                  列出可捕获窗口\n"
        "  --selftest              自建测试窗跑 3 秒自检\n"
        "  --dump-config           打印 config.json 生效内容（含 presetVersion/模式描述）并退出\n"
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

    // DEBT-001：上一次放大若被 SIGKILL 打断，游戏窗口可能仍被压在 _NET_WM_STATE_BELOW 下。
    // 这里在两条路径（GUI / CLI）之前先清掉残留，并把提示留给 GUI 显示一次。
    const QString staleNotice = ws::cleanStaleActiveScaleState();
    if (!staleNotice.isEmpty()) {
        std::fprintf(stderr, "ws: %s\n", staleNotice.toUtf8().constData());
    }

    ws::Options options;
    bool cliExplicit = false; //!< 出现任一原 CLI 选项 -> 走 runScaling（不启动界面）
    bool scaleNow = false;
    bool trayOnly = false;
    QString smokeDir;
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
        if (arg == QLatin1String("--scale")) {
            scaleNow = true;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--windowed")) {
            // GAP-002：--windowed 本身就是"放大"，因此不需要再给 --scale。
            options.windowed = true;
            scaleNow = true;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--p1-selftest")) {
            options.p1Selftest = true;
            continue;
        }
        if (arg == QLatin1String("--eis-selftest")) {
            options.eisSelftest = true;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--input-selftest")) {
            options.inputSelftest = true;
            continue;
        }
        if (arg == QLatin1String("--input-trace")) {
            options.inputTrace = true;
            continue;
        }
        if (arg == QLatin1String("--crash-selftest")) {
            options.crashSelftest = true;
            continue;
        }
        if (arg.startsWith(QLatin1String("--input="))) {
            options.input = arg.mid(int(std::strlen("--input=")));
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--input")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --input 需要参数（auto|portal|synthetic）\n");
                return 2;
            }
            options.input = value;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--tray")) {
            trayOnly = true;
            continue;
        }
        if (arg == QLatin1String("--ui-smoke")) {
            QString value;
            if (!next(&value) || value.trimmed().isEmpty()) {
                std::fprintf(stderr, "ws: --ui-smoke 需要目录参数\n");
                return 2;
            }
            smokeDir = value;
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
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--window")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --window 需要参数\n");
                return 2;
            }
            options.window = value;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--chain")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --chain 需要参数\n");
                return 2;
            }
            options.chain = value;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--set")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --set 需要参数\n");
                return 2;
            }
            options.sets.append(value);
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--hud")) {
            QString value;
            if (!next(&value) || !parseOnOff(value, &options.hud)) {
                std::fprintf(stderr, "ws: --hud 只接受 on/off\n");
                return 2;
            }
            cliExplicit = true;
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
            cliExplicit = true;
            continue;
        }

        std::fprintf(stderr, "ws: 未知参数 %s\n", arg.toUtf8().constData());
        usage();
        return 2;
    }

    // --dump-config 打印的就是 GUI 用的 config.json（settings schema）。
    // 必须早于 legacy 配置加载：否则首次运行会被旧 schema 抢先写盘，把预设迁移挤掉。
    if (options.dumpConfig) {
        ws::settings::AppSettings settings;
        ws::settings::LoadReport report;
        QString configError;
        ws::settings::loadSettings(&settings, &configError, &report);
        if (!configError.isEmpty()) {
            std::fprintf(stderr, "ws: %s\n", configError.toUtf8().constData());
        }
        if (!report.backupPath.isEmpty()) {
            std::fprintf(stderr,
                         "ws: 旧配置（presetVersion=%d）已备份为 %s，缩放模式已按内置预设替换为 %d 条\n",
                         report.previousVersion, report.backupPath.toUtf8().constData(),
                         int(report.modeNames.size()));
        }
        std::printf("%s",
                    QJsonDocument(ws::settings::settingsToJson(settings))
                        .toJson(QJsonDocument::Indented)
                        .constData());
        std::fflush(stdout);
        return 0;
    }

    // 只有 CLI 路径才读 legacy 配置：GUI 路径由 src/core/settings 独占 config.json，
    // 否则首次运行会被旧 schema 抢先写盘。
    ws::Config config;
    const bool needLegacyConfig =
        options.selftest || options.p1Selftest || cliExplicit;
    if (needLegacyConfig) {
        QString configError;
        ws::loadConfig(&config, &configError);
        if (!configError.isEmpty()) {
            std::fprintf(stderr, "ws: %s\n", configError.toUtf8().constData());
        }
    }

    if (needLegacyConfig && !options.chain.isEmpty()) {
        QVector<ws::ChainEntry> chain;
        QString error;
        if (!ws::parseChainList(options.chain, &chain, &error)) {
            std::fprintf(stderr, "ws: %s\n", error.toUtf8().constData());
            return 2;
        }
        config.chain = chain;
    }

    if (needLegacyConfig) {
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
    }

    if (options.list) {
        return ws::runList();
    }
    if (!smokeDir.isEmpty()) {
        return ws::ui::runUiSmoke(smokeDir);
    }
    if (options.selftest) {
        return ws::runSelftest(options, config);
    }
    if (options.p1Selftest) {
        return ws::runP1Selftest(options, config);
    }
    if (options.inputSelftest) {
        return ws::runInputSelftest(options);
    }
    if (options.eisSelftest) {
        return ws::runEisSelftest();
    }
    if (options.crashSelftest) {
        return ws::runCrashSelftest();
    }
    if (cliExplicit || scaleNow) {
        return ws::runScaling(options, config);
    }

    // 不带参数 / --tray：启动界面（--tray 只驻留托盘）。
    ws::ui::MainWindow window;
    window.setTrayForced(trayOnly);
    if (!trayOnly) {
        window.showMainWindow();
    }
    // installSignalHandlers 只置退出标志（原来由 runScaling 的守卫定时器消费）；
    // 界面模式必须自己轮询，否则 Ctrl-C / SIGTERM 停不下进程。
    QTimer guard;
    QObject::connect(&guard, &QTimer::timeout, &app, [&app] {
        if (ws::quitRequested()) {
            app.quit();
        }
    });
    guard.start(150);
    return app.exec();
}
