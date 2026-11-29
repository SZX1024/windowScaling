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
#include "core/host/logger.h"
#include "core/host/single_instance.h"
#include "core/magpiefx/shader_cache.h"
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
        "  --crash-selftest       故意 SIGSEGV：验证崩溃处理器只写标记并 _exit(139)（不碰 Xlib）\n"
        "  --ui-smoke <目录>      把 5 个页面 grab() 存成 PNG 后退出（验收用）\n"
        "  --window <id|标题片段>   指定目标窗（缺省自动挑活动/面积最大的可用窗口）\n"
        "  --chain \"A,B\"          覆盖默认效果链（如 \"Bilinear,CAS/CAS\"）\n"
        "  --set \"效果.参数=值\"    覆盖参数，可重复（如 \"CAS/CAS.sharpness=0.8\"）\n"
        "  --hud on|off            初始 HUD 开关（缺省 on）\n"
        "  --scale-mode <mode>     呈现缩放模式 fit|integer|stretch\n"
        "  --multi-monitor <mode>  多屏策略 closest|intersected|all\n"
        "  --3d-game-mode          3D 游戏模式（全屏/关工具栏/关重复帧检测）\n"
        "  --no-damage             关闭 XDamage 门控，回退定时抓取\n"
        "  --seconds N             运行 N 秒后自动退出\n"
        "  --portable              启用便携模式（配置/缓存/日志随程序目录）\n"
        "  --allow-multiple        允许启动多个实例\n"
        "  --log-level <lvl>       日志级别 debug|info|warn|error\n"
        "  --ipc <cmd>             向运行中的实例发送 IPC 命令并退出\n"
        "  --list                  列出可捕获窗口\n"
        "  --selftest              自建测试窗跑 3 秒自检\n"
        "  --dump-config           打印 config.json 生效内容（含 presetVersion/模式描述）并退出\n"
        "热键: Esc 退出  F1 HUD  F2 循环缩放模式  F3 等比/整数/拉伸\n");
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
    // 宿主窗口/捕获/输入全基于 X11 Window ID；Wayland 会话下默认走 xcb（尊重显式 QT_QPA_PLATFORM）。
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")
        && !qEnvironmentVariableIsEmpty("DISPLAY")) {
        qputenv("QT_QPA_PLATFORM", "xcb");
    }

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
        if (arg == QLatin1String("--crash-selftest")) {
            options.crashSelftest = true;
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
        if (arg == QLatin1String("--scale-mode")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --scale-mode 需要 fit|integer|stretch\n");
                return 2;
            }
            options.scaleMode = value;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--multi-monitor")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --multi-monitor 需要 closest|intersected|all\n");
                return 2;
            }
            options.multiMonitorMode = value;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--3d-game-mode")) {
            options.game3DMode = true;
            cliExplicit = true;
            continue;
        }
        if (arg == QLatin1String("--portable")) {
            options.portable = true;
            continue;
        }
        if (arg == QLatin1String("--allow-multiple")) {
            options.allowMultiple = true;
            continue;
        }
        if (arg == QLatin1String("--log-level")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --log-level 需要级别参数\n");
                return 2;
            }
            options.logLevel = value;
            continue;
        }
        if (arg == QLatin1String("--ipc")) {
            QString value;
            if (!next(&value)) {
                std::fprintf(stderr, "ws: --ipc 需要命令参数\n");
                return 2;
            }
            options.ipcCommand = value;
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

    if (options.portable) {
        ws::settings::setPortableModeFlag(true);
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

    const QString portableCacheDir = ws::settings::portableShaderCacheDirectory();
    if (!portableCacheDir.isEmpty()) {
        magpiefx::ShaderCache::setCacheDirectoryOverride(portableCacheDir);
    }
    ws::Logger::init(ws::settings::logDirectory(), ws::Logger::levelFromName(options.logLevel));
    struct LoggerGuard {
        ~LoggerGuard() { ws::Logger::shutdown(); }
    } loggerGuard;

    if (!options.ipcCommand.isEmpty()) {
        QString reply;
        if (!ws::SingleInstance::sendCommand(ws::SingleInstance::defaultServerName(),
                                             options.ipcCommand, &reply)) {
            std::fprintf(stderr, "ws: 未找到运行中的实例（IPC 失败: %s）\n",
                         options.ipcCommand.toUtf8().constData());
            return 1;
        }
        std::printf("%s\n", reply.toUtf8().constData());
        return 0;
    }

    if (!smokeDir.isEmpty()) {
        return ws::ui::runUiSmoke(smokeDir);
    }

    // DEBT-001：仅在真正进入放大会话/GUI 宿主前清理上次崩溃残留；
    // 避开 --help / --dump-config / --list / --ipc / --ui-smoke 等只读或客户端命令。
    const QString staleNotice = ws::cleanStaleActiveScaleState();
    if (!staleNotice.isEmpty()) {
        std::fprintf(stderr, "ws: %s\n", staleNotice.toUtf8().constData());
    }

    if (options.selftest) {
        return ws::runSelftest(options, config);
    }
    if (options.p1Selftest) {
        return ws::runP1Selftest(options, config);
    }
    if (options.crashSelftest) {
        return ws::runCrashSelftest();
    }
    if (cliExplicit || scaleNow) {
        return ws::runScaling(options, config);
    }

    ws::SingleInstance singleInstance;
    if (!options.allowMultiple && !singleInstance.listen()) {
        QString reply;
        ws::SingleInstance::sendCommand(ws::SingleInstance::defaultServerName(),
                                        QStringLiteral("SHOW"), &reply);
        return 0;
    }

    // 不带参数 / --tray：启动界面（--tray 只驻留托盘）。
    ws::ui::MainWindow window;
    window.setTrayForced(trayOnly);
    if (singleInstance.isListening()) {
        singleInstance.setCommandHandler([&window](const QString& cmd) -> QString {
            const QString trimmed = cmd.trimmed();
            const QString upper = trimmed.toUpper();
            if (upper == QLatin1String("SHOW")) {
                window.showMainWindow();
                return QStringLiteral("OK");
            }
            if (upper == QLatin1String("STOP")) {
                return window.stopScaling() ? QStringLiteral("OK") : QStringLiteral("NOT_SCALING");
            }
            if (upper == QLatin1String("TOGGLE_WINDOWED")) {
                return window.toggleWindowed() ? QStringLiteral("OK") : QStringLiteral("ERR");
            }
            if (upper == QLatin1String("SCREENSHOT")) {
                return window.takeScreenshotNow() ? QStringLiteral("OK") : QStringLiteral("ERR");
            }
            if (upper == QLatin1String("PASS_SCREENSHOTS")) {
                return window.takePassScreenshotsNow().join(QLatin1Char('\n'));
            }
            if (upper == QLatin1String("STATUS")) {
                return window.statusJson();
            }
            if (upper == QLatin1String("QUIT")) {
                QCoreApplication::quit();
                return QStringLiteral("OK");
            }
            if (upper.startsWith(QLatin1String("SCALE"))) {
                unsigned long winId = 0;
                const QString rest = trimmed.mid(5).trimmed();
                if (!rest.isEmpty()) {
                    bool ok = false;
                    winId = rest.toULong(&ok, 0);
                    if (!ok) {
                        return QStringLiteral("ERR_BAD_WINDOW_ID");
                    }
                }
                window.startScaling(winId);
                return QStringLiteral("OK");
            }
            return QStringLiteral("ERR_UNKNOWN");
        });
    }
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
