// test_features：离线验收新增 v0.4/Magpie 对标特性（配置导出导入/便携模式/自启/日志轮转/单实例IPC/D-Bus/光标覆盖层/多显示器策略/多语言）。

#include "core/host/cursor_overlay.h"
#include "core/host/dbus_service.h"
#include "core/host/display_options.h"
#include "core/host/logger.h"
#include "core/host/monitor_helper.h"
#include "core/host/screenshot.h"
#include "core/host/single_instance.h"
#include "core/host/state_guard.h"
#include "core/settings/settings.h"
#include "ui/effect_catalog.h"
#include "ui/pages.h"
#include "ui/ui_strings.h"

#include <QApplication>
#include <QByteArray>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QListWidget>
#include <QPainter>
#include <QPoint>
#include <QPushButton>
#include <QRect>
#include <QSize>
#include <QTemporaryDir>

#include <atomic>
#include <cstdio>
#include <thread>
#include <unistd.h>

namespace {

int g_checks = 0;
int g_failures = 0;

void check(bool condition, const char* expr, const char* file, int line)
{
    ++g_checks;
    if (!condition) {
        ++g_failures;
        std::printf("FAIL %s:%d: %s\n", file, line, expr);
    }
}

#define CHECK(cond) check((cond), #cond, __FILE__, __LINE__)

void section(const char* name)
{
    std::printf("[测试] %s\n", name);
}

void testSettingsRoundTripAndExportImport()
{
    section("AppSettings 字段往返 + ScalingMode 导出/导入/合并");
    ws::settings::AppSettings orig = ws::settings::defaultSettings();
    orig.language = QStringLiteral("ja");
    orig.autoScaleEnabled = true;
    orig.firstRunCompleted = true;
    orig.launchAtStartup = true;
    orig.keepScreenOn = true;
    orig.inlineEffectParams = true;
    orig.touchEnabled = true;
    orig.minFrameRate = 30;
    orig.profiles[0].scaleMode = QStringLiteral("stretch");
    orig.profiles[0].multiMonitorMode = QStringLiteral("intersected");
    orig.profiles[0].is3DGameMode = true;
    orig.profiles[0].captureTitleBar = true;
    orig.profiles[0].duplicateFrameDetectionMode = QStringLiteral("always");
    orig.profiles[0].drawCursor = true;
    orig.profiles[0].cursorScaling = 1.5;
    orig.profiles[0].cursorInterpolationMode = QStringLiteral("bilinear");
    orig.profiles[0].adjustCursorSpeed = false;
    orig.profiles[0].autoHideCursor = true;
    orig.profiles[0].autoHideCursorDelay = 5.5;

    ws::settings::AppSettings decoded;
    QString err;
    CHECK(ws::settings::settingsFromJson(ws::settings::settingsToJson(orig), &decoded, &err));
    CHECK(decoded.language == QLatin1String("ja"));
    CHECK(decoded.autoScaleEnabled);
    CHECK(decoded.firstRunCompleted);
    CHECK(decoded.launchAtStartup);
    CHECK(decoded.keepScreenOn);
    CHECK(decoded.inlineEffectParams);
    CHECK(decoded.touchEnabled);
    CHECK(decoded.minFrameRate == 30);
    CHECK(decoded.profiles[0].scaleMode == QLatin1String("stretch"));
    CHECK(decoded.profiles[0].multiMonitorMode == QLatin1String("intersected"));
    CHECK(decoded.profiles[0].is3DGameMode);
    CHECK(decoded.profiles[0].captureTitleBar);
    CHECK(decoded.profiles[0].duplicateFrameDetectionMode == QLatin1String("always"));
    CHECK(decoded.profiles[0].drawCursor);
    CHECK(decoded.profiles[0].cursorScaling == 1.5);
    CHECK(decoded.profiles[0].cursorInterpolationMode == QLatin1String("bilinear"));
    CHECK(!decoded.profiles[0].adjustCursorSpeed);
    CHECK(decoded.profiles[0].autoHideCursor);
    CHECK(decoded.profiles[0].autoHideCursorDelay == 5.5);

    const QJsonObject exported = ws::settings::exportScalingModesJson(orig.scalingModes);
    const QByteArray bytes = QJsonDocument(exported).toJson(QJsonDocument::Compact);
    QVector<ws::settings::ScalingMode> imported;
    CHECK(ws::settings::importScalingModesJson(bytes, &imported, &err));
    CHECK(imported.size() == orig.scalingModes.size());

    QVector<ws::settings::ScalingMode> bad;
    CHECK(!ws::settings::importScalingModesJson(QByteArray("{not-json"), &bad, &err));
    CHECK(!ws::settings::importScalingModesJson(QByteArray("{\"scalingModes\":[]}"), &bad, &err));

    ws::settings::AppSettings target = ws::settings::defaultSettings();
    ws::settings::ScalingMode custom;
    custom.name = QStringLiteral("CustomMergedMode");
    custom.description = QStringLiteral("desc");
    ws::settings::EffectEntry e;
    e.effect = QStringLiteral("CAS/CAS");
    custom.effects = {e};
    ws::settings::mergeImportedScalingModes(&target, {custom}, true);
    CHECK(ws::settings::scalingModeNames(target).contains(QStringLiteral("CustomMergedMode")));
}

void testPortableAndAutostart()
{
    section("便携模式与 XDG 开机自启 .desktop");
    QTemporaryDir portableTmp;
    QTemporaryDir xdgTmp;
    CHECK(portableTmp.isValid());
    CHECK(xdgTmp.isValid());

    const QByteArray prevPortableEnv = qgetenv("WSCALING_PORTABLE_DIR");
    const QByteArray prevXdgEnv = qgetenv("XDG_CONFIG_HOME");
    qputenv("WSCALING_PORTABLE_DIR", portableTmp.path().toUtf8());
    qputenv("XDG_CONFIG_HOME", xdgTmp.path().toUtf8());

    ws::settings::setPortableModeFlag(false);
    QString err;
    CHECK(ws::settings::setPortableMode(false, &err));
    CHECK(!ws::settings::isPortableMode());
    CHECK(ws::settings::portableShaderCacheDirectory().isEmpty());

    CHECK(ws::settings::setPortableMode(true, &err));
    CHECK(ws::settings::isPortableMode());
    CHECK(ws::settings::configDirectory() == QDir(portableTmp.path()).absolutePath());
    CHECK(ws::settings::logDirectory() == QDir(portableTmp.path()).absoluteFilePath(QStringLiteral("logs")));
    CHECK(ws::settings::portableShaderCacheDirectory()
          == QDir(portableTmp.path()).absoluteFilePath(QStringLiteral("shader-cache")));

    CHECK(ws::settings::setPortableMode(false, &err));
    CHECK(!ws::settings::isPortableMode());

    // Autostart
    CHECK(!ws::settings::isAutostartEnabled());
    CHECK(ws::settings::setAutostartEnabled(true, QStringLiteral("/usr/local/bin/ws"), &err));
    CHECK(ws::settings::isAutostartEnabled());
    QFile desktopFile(ws::settings::autostartFilePath());
    CHECK(desktopFile.open(QIODevice::ReadOnly | QIODevice::Text));
    const QString desktopText = QString::fromUtf8(desktopFile.readAll());
    desktopFile.close();
    CHECK(desktopText.contains(QStringLiteral("Exec=\"/usr/local/bin/ws\" --tray")));
    CHECK(desktopText.contains(QStringLiteral("Type=Application")));

    CHECK(ws::settings::setAutostartEnabled(false, QString(), &err));
    CHECK(!ws::settings::isAutostartEnabled());

    if (prevPortableEnv.isEmpty()) {
        qunsetenv("WSCALING_PORTABLE_DIR");
    } else {
        qputenv("WSCALING_PORTABLE_DIR", prevPortableEnv);
    }
    if (prevXdgEnv.isEmpty()) {
        qunsetenv("XDG_CONFIG_HOME");
    } else {
        qputenv("XDG_CONFIG_HOME", prevXdgEnv);
    }
}

void testLoggerRotation()
{
    section("轮转日志器 Logger");
    QTemporaryDir dir;
    CHECK(dir.isValid());

    CHECK(ws::Logger::levelFromName(QStringLiteral("debug")) == ws::LogLevel::Debug);
    CHECK(ws::Logger::levelFromName(QStringLiteral("warn")) == ws::LogLevel::Warning);
    CHECK(ws::Logger::levelFromName(QStringLiteral("error")) == ws::LogLevel::Error);

    CHECK(ws::Logger::init(dir.path(), ws::LogLevel::Info, 256, 3));
    ws::Logger::log(ws::LogLevel::Debug, QStringLiteral("test"), QStringLiteral("should-be-filtered"));
    for (int i = 0; i < 20; ++i) {
        ws::Logger::log(ws::LogLevel::Info, QStringLiteral("test"),
                        QStringLiteral("log rotation payload line index=%1 padding-0123456789ABCDEF")
                            .arg(i));
    }
    const QString cur = ws::Logger::currentLogFile();
    ws::Logger::shutdown();

    CHECK(QFileInfo::exists(cur));
    CHECK(QFileInfo::exists(cur + QStringLiteral(".1")));
    QFile curFile(cur);
    QFile rotFile(cur + QStringLiteral(".1"));
    QString combined;
    if (curFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        combined += QString::fromUtf8(curFile.readAll());
    }
    if (rotFile.open(QIODevice::ReadOnly | QIODevice::Text)) {
        combined += QString::fromUtf8(rotFile.readAll());
    }
    CHECK(!combined.contains(QStringLiteral("should-be-filtered")));
    CHECK(combined.contains(QStringLiteral("log rotation payload")));
}

void testSingleInstanceIpc()
{
    section("SingleInstance 本地 IPC");
    const QString name = QStringLiteral("windowScaling-test-%1").arg(QCoreApplication::applicationPid());

    ws::SingleInstance primary;
    primary.setCommandHandler([](const QString& cmd) -> QString {
        if (cmd == QLatin1String("ECHO_TEST")) {
            return QStringLiteral("ECHO_OK");
        }
        return QStringLiteral("UNKNOWN");
    });
    CHECK(primary.listen(name));

    std::atomic<bool> rpcDone{false};
    bool secondaryRejected = false;
    bool pingOk = false;
    QString pingReply;
    bool echoOk = false;
    QString echoReply;
    std::thread client([&] {
        ws::SingleInstance secondaryInThread;
        secondaryRejected = !secondaryInThread.listen(name);
        pingOk = ws::SingleInstance::sendCommand(name, QStringLiteral("PING"), &pingReply, 1500);
        echoOk = ws::SingleInstance::sendCommand(name, QStringLiteral("ECHO_TEST"), &echoReply, 1500);
        rpcDone.store(true);
    });
    QElapsedTimer timer;
    timer.start();
    while (!rpcDone.load() && timer.elapsed() < 3000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    client.join();
    CHECK(secondaryRejected);
    CHECK(pingOk && pingReply == QLatin1String("PONG"));
    CHECK(echoOk && echoReply == QLatin1String("ECHO_OK"));

    primary.close();
    CHECK(!primary.isListening());
    ws::SingleInstance takeover;
    CHECK(takeover.listen(name));
    takeover.close();
}

void testDBusService()
{
    section("DBusService 回调与注册");
    ws::DBusService service;
    ws::DBusService::Handlers handlers;
    bool stopCalled = false;
    handlers.status = []() { return QStringLiteral("{\"scaling\":false}"); };
    handlers.stop = [&stopCalled]() {
        stopCalled = true;
        return true;
    };
    handlers.listModes = []() { return QStringList{QStringLiteral("默认")}; };
    service.setHandlers(handlers);
    CHECK(service.handlers().status() == QLatin1String("{\"scaling\":false}"));
    CHECK(service.handlers().stop());
    CHECK(stopCalled);
    CHECK(service.handlers().listModes() == QStringList{QStringLiteral("默认")});

    // 会话总线在无 dbus-daemon 的 CI 容器下可能不可连接，因此仅确保安全调用不崩溃。
    const bool registered = service.registerService(
        QStringLiteral("org.windowscaling.Test%1").arg(QCoreApplication::applicationPid()),
        QStringLiteral("/org/windowscaling/Test"));
    if (registered) {
        CHECK(service.isRegistered());
        service.notifyScalingStateChanged(true, 0x1234, QStringLiteral("默认"));
        service.notifyScreenshotSaved(QStringLiteral("/tmp/test.png"));
        service.unregisterService();
        CHECK(!service.isRegistered());
    }
}

void testCursorOverlayAndMonitorHelper()
{
    section("CursorOverlay / MonitorHelper / DisplayOptions / SaveDds / 多语言");
    ws::CursorOverlay cursor;
    ws::CursorConfig cfg;
    cfg.enabled = true;
    cfg.scaling = 0.0;
    cfg.adjustSpeed = true;
    cursor.setConfig(cfg);

    const QImage fallback = ws::CursorOverlay::fallbackArrowImage();
    CHECK(!fallback.isNull() && fallback.width() == 24 && fallback.height() == 24);
    CHECK(cursor.effectiveScale(QSize(640, 360), QRect(0, 0, 1280, 720)) == 2.0);
    const QPointF adj = cursor.adjustedPosition(QPointF(100, 100), QPointF(120, 100),
                                                QSize(640, 360), QRect(0, 0, 1280, 720));
    CHECK(adj.x() > 100.0 && adj.x() < 120.0);

    QImage canvas(64, 64, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    {
        QPainter painter(&canvas);
        cursor.paint(painter, QPoint(20, 20), QSize(640, 360), QRect(0, 0, 1280, 720));
    }
    int nonZeroAlpha = 0;
    for (int y = 0; y < canvas.height(); ++y) {
        for (int x = 0; x < canvas.width(); ++x) {
            if (qAlpha(canvas.pixel(x, y)) > 0) {
                ++nonZeroAlpha;
            }
        }
    }
    CHECK(nonZeroAlpha > 10);

    // Multi-monitor pure geometry helper
    const QVector<QRect> screens = {QRect(0, 0, 1920, 1080), QRect(1920, 0, 1920, 1080)};
    const QRect straddle(1800, 200, 400, 300); // spans both monitors, more on screen 1 if right is bigger? 120 vs 280
    CHECK(ws::resolveOverlayGeometry(straddle, screens, QStringLiteral("closest")) == screens.at(1));
    CHECK(ws::resolveOverlayGeometry(straddle, screens, QStringLiteral("intersected"))
          == QRect(0, 0, 3840, 1080));
    CHECK(ws::resolveOverlayGeometry(QRect(100, 100, 640, 360), screens, QStringLiteral("intersected"))
          == screens.at(0));
    CHECK(ws::resolveOverlayGeometry(QRect(100, 100, 640, 360), screens, QStringLiteral("all"))
          == QRect(0, 0, 3840, 1080));

    // Screenshot::saveDds
    QTemporaryDir ddsDir;
    CHECK(ddsDir.isValid());
    QImage sample(16, 16, QImage::Format_RGBA8888);
    sample.fill(QColor(255, 64, 32, 255));
    const QString ddsPath = ddsDir.path() + QStringLiteral("/pass.dds");
    CHECK(ws::Screenshot::saveDds(sample, ddsPath));
    QFile ddsFile(ddsPath);
    CHECK(ddsFile.open(QIODevice::ReadOnly));
    const QByteArray header = ddsFile.read(4);
    CHECK(header == QByteArray("DDS ", 4));
    CHECK(ddsFile.size() == 128 + 16 * 16 * 4);

    // 4 languages in ui_strings
    ws::ui::setLanguage(QStringLiteral("zh-hans"));
    const QString sHans = ws::ui::text("nav.settings");
    ws::ui::setLanguage(QStringLiteral("zh-hant"));
    const QString sHant = ws::ui::text("nav.settings");
    ws::ui::setLanguage(QStringLiteral("en"));
    const QString sEn = ws::ui::text("nav.settings");
    ws::ui::setLanguage(QStringLiteral("ja"));
    const QString sJa = ws::ui::text("nav.settings");
    CHECK(!sHans.isEmpty() && !sHant.isEmpty() && !sEn.isEmpty() && !sJa.isEmpty());
    CHECK(sHans != sHant && sHans != sEn && sEn != sJa);
    ws::ui::setLanguage(QStringLiteral("zh-hans"));
}

void testUiModeSelectionSync()
{
    section("HomePage / ScalingModesPage 缩放模式选择与联动");
    ws::settings::AppSettings settings = ws::settings::defaultSettings();
    CHECK(settings.scalingModes.size() >= 12);
    CHECK(settings.profiles[0].scalingMode == QStringLiteral("默认"));

    ws::ui::EffectCatalog catalog;
    ws::ui::HomePage home(&settings);
    ws::ui::ScalingModesPage modesPage(&settings, &catalog);

    QString emittedMode;
    QString requestedMode;
    QObject::connect(&home, &ws::ui::HomePage::modeSelected,
                     [&emittedMode](const QString& mode) { emittedMode = mode; });
    QObject::connect(&home, &ws::ui::HomePage::scaleRequested,
                     [&requestedMode](unsigned long, const QString& mode) {
                         requestedMode = mode;
                     });

    // HomePage 中的第二个 QComboBox 为缩放模式选择框（第一个是目标窗口）。
    const QList<QComboBox*> combos = home.findChildren<QComboBox*>();
    CHECK(combos.size() >= 2);
    if (combos.size() >= 2) {
        QComboBox* modeCombo = combos.at(1);
        const int targetIdx = modeCombo->findText(QStringLiteral("超轻量化"));
        CHECK(targetIdx >= 0);
        modeCombo->setCurrentIndex(targetIdx);
        CHECK(home.selectedMode() == QStringLiteral("超轻量化"));
        CHECK(emittedMode == QStringLiteral("超轻量化"));
        CHECK(settings.profiles[0].scalingMode == QStringLiteral("超轻量化"));
        CHECK(!settings.chain.isEmpty()
              && settings.chain.at(0).effect == QLatin1String("CuNNy2/CuNNy-faster-NVL"));
    }

    // 通过缩放模式页「设为默认模式」切换回「轻量化」，并验证同步到默认配置档和列表标记。
    QListWidget* list = modesPage.findChild<QListWidget*>();
    CHECK(list != nullptr);
    QPushButton* setDefaultBtn = nullptr;
    for (QPushButton* btn : modesPage.findChildren<QPushButton*>()) {
        if (btn->text() == ws::ui::text("modes.setDefault")) {
            setDefaultBtn = btn;
            break;
        }
    }
    CHECK(setDefaultBtn != nullptr);
    if (list && setDefaultBtn) {
        int lightRow = -1;
        for (int i = 0; i < settings.scalingModes.size(); ++i) {
            if (settings.scalingModes.at(i).name == QStringLiteral("轻量化")) {
                lightRow = i;
                break;
            }
        }
        CHECK(lightRow >= 0);
        list->setCurrentRow(lightRow);
        setDefaultBtn->click();
        CHECK(settings.profiles[0].scalingMode == QStringLiteral("轻量化"));
        CHECK(!settings.chain.isEmpty() && settings.chain.at(0).effect == QLatin1String("Bicubic"));
        home.reloadModes();
        CHECK(home.selectedMode() == QStringLiteral("轻量化"));
    }

    const ws::settings::ScalingMode* lookedUp =
        ws::settings::scalingModeFor(settings, settings.profiles[0].scalingMode);
    CHECK(lookedUp != nullptr && lookedUp->name == QStringLiteral("轻量化"));
    Q_UNUSED(requestedMode);
}

void testStateGuardLivePidProtection()
{
    section("state_guard 保护运行中实例（不误删 active-scale.json）");
    QTemporaryDir runtimeDir;
    CHECK(runtimeDir.isValid());
    const QByteArray oldRuntime = qgetenv("XDG_RUNTIME_DIR");
    qputenv("XDG_RUNTIME_DIR", runtimeDir.path().toUtf8());

    ws::ActiveScaleState liveState;
    liveState.windowId = 0x123456;
    liveState.belowSet = true;
    liveState.pid = static_cast<qint64>(::getppid());
    liveState.keys = {QStringLiteral("scaleFullscreen=Ctrl+Alt+M")};
    QString err;
    CHECK(ws::writeActiveScaleState(liveState, &err));
    CHECK(QFileInfo::exists(ws::activeScaleStatePath()));

    const QString liveNotice = ws::cleanStaleActiveScaleState();
    CHECK(liveNotice.isEmpty());
    CHECK(QFileInfo::exists(ws::activeScaleStatePath()));

    ws::ActiveScaleState deadState = liveState;
    deadState.belowSet = false;
    deadState.pid = 999999999LL;
    CHECK(ws::writeActiveScaleState(deadState, &err));
    const QString deadNotice = ws::cleanStaleActiveScaleState();
    CHECK(!deadNotice.isEmpty());
    CHECK(!QFileInfo::exists(ws::activeScaleStatePath()));

    if (oldRuntime.isEmpty()) {
        qunsetenv("XDG_RUNTIME_DIR");
    } else {
        qputenv("XDG_RUNTIME_DIR", oldRuntime);
    }
}

} // namespace

int main(int argc, char** argv)
{
    if (qgetenv("QT_QPA_PLATFORM").isEmpty()) {
        qputenv("QT_QPA_PLATFORM", "offscreen");
    }
    QApplication app(argc, argv);

    testSettingsRoundTripAndExportImport();
    testPortableAndAutostart();
    testLoggerRotation();
    testSingleInstanceIpc();
    testDBusService();
    testCursorOverlayAndMonitorHelper();
    testUiModeSelectionSync();
    testStateGuardLivePidProtection();

    std::printf("\n断言 %d 个，失败 %d 个 -> %s\n", g_checks, g_failures,
                g_failures == 0 ? "PASS" : "FAIL");
    return g_failures == 0 ? 0 : 1;
}
