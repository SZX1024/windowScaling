#include "host_app.h"

#include "input_mapping.h"
#include "pointer_tracker.h"
#include "portal_input.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QWidget>

#include <cstdio>
#include <ctime>

namespace {

int g_failures = 0;

void check(bool condition, const char *what)
{
    std::printf("  [%s] %s\n", condition ? "PASS" : "FAIL", what);
    if (!condition) {
        ++g_failures;
    }
}

void pump(int ms)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
        struct timespec ts {
            0, 2 * 1000 * 1000
        };
        nanosleep(&ts, nullptr);
    }
}

bool nearly(qreal a, qreal b, qreal tolerance = 0.01)
{
    return qAbs(a - b) <= tolerance;
}

//! --eis-selftest 的接收窗：全屏 + 记录 MotionNotify/ButtonPress（与探测工具同构）。
class EisProbeWindow : public QWidget {
public:
    EisProbeWindow()
    {
        setMouseTracking(true);
        setWindowTitle(QStringLiteral("ws-eis-selftest"));
        setAttribute(Qt::WA_OpaquePaintEvent, true);
        setCursor(Qt::BlankCursor);
    }

    int motions = 0;
    int presses = 0;
    int releases = 0;
    QPoint firstMotion{-1, -1};
    QPoint pressPos{-1, -1};
    unsigned int pressMask = 0;

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(24, 26, 32));
        painter.setPen(QColor(230, 230, 230));
        painter.drawText(rect().adjusted(24, 24, -24, -24), Qt::AlignTop | Qt::TextWordWrap,
                         QStringLiteral("ws --eis-selftest 接收窗\n"
                                        "若系统弹出远程桌面授权框，请点【允许 / Share】"));
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        ++motions;
        if (firstMotion.x() < 0) {
            firstMotion = event->position().toPoint();
        }
    }
    void mousePressEvent(QMouseEvent *event) override
    {
        ++presses;
        pressPos = event->position().toPoint();
        pressMask = unsigned(event->buttons());
    }
    void mouseReleaseEvent(QMouseEvent *) override { ++releases; }
};

} // namespace

int ws::runInputSelftest(const Options &options)
{
    Q_UNUSED(options)
    std::printf("=== ws --input-selftest（虚拟光标累积 / 热区 / 坐标映射 / auto 回退 / "
                "标定选优 / 50 次 start-stop 压力 / trace 格式）===\n");
    g_failures = 0;

    // ---- 1. 虚拟光标：一串 raw delta 的累积与夹取 ----
    std::printf("\n[1] 虚拟光标累积（屏幕 2560x1440，起点 (1000,700)）\n");
    PointerTracker tracker;
    tracker.setScreenSize(QSize(2560, 1440));
    tracker.setPosition(QPointF(1000, 700));
    struct Step {
        QPointF delta;
        QPointF expect;
    };
    const Step steps[] = {
        {QPointF(10, -5), QPointF(1010, 695)},
        {QPointF(0, 0), QPointF(1010, 695)},      // 零增量 = 不动
        {QPointF(-2000, 0), QPointF(0, 695)},     // 左边界夹取
        {QPointF(0, 5000), QPointF(0, 1439)},     // 下边界夹取（height-1）
        {QPointF(4000, -5000), QPointF(2559, 0)}, // 右上夹取
    };
    for (int i = 0; i < int(sizeof(steps) / sizeof(steps[0])); ++i) {
        const QPointF got = tracker.applyDelta(steps[i].delta);
        const bool ok = nearly(got.x(), steps[i].expect.x()) && nearly(got.y(), steps[i].expect.y());
        std::printf("  [%s] delta=(%.0f,%.0f) -> (%.0f,%.0f) 期望 (%.0f,%.0f)\n",
                    ok ? "PASS" : "FAIL", steps[i].delta.x(), steps[i].delta.y(), got.x(), got.y(),
                    steps[i].expect.x(), steps[i].expect.y());
        if (!ok) {
            ++g_failures;
        }
    }

    // ---- 2. 工具栏热区切换 ----
    std::printf("\n[2] 工具栏热区切换（热区 = 屏幕 (768,10) 1024x34）\n");
    tracker.setHotZone(QRectF(768, 10, 1024, 34), true);
    tracker.setPosition(QPointF(1000, 700));
    check(tracker.zone() == PointerTracker::Zone::Game, "起点 (1000,700) 在热区外 -> Game");
    tracker.applyDelta(QPointF(0, -680));
    check(tracker.zone() == PointerTracker::Zone::Toolbar, "移到 (1000,20) 落在热区内 -> Toolbar");
    tracker.applyDelta(QPointF(0, 100));
    check(tracker.zone() == PointerTracker::Zone::Game, "移到 (1000,120) 离开热区 -> Game");
    tracker.setPosition(QPointF(1000, 20));
    tracker.setHotZone(QRectF(768, 10, 1024, 34), false);
    check(tracker.zone() == PointerTracker::Zone::Game, "工具栏不可见时热区禁用 -> Game");
    // 边界：热区下沿 y=44 之外
    tracker.setHotZone(QRectF(768, 10, 1024, 34), true);
    tracker.setPosition(QPointF(1000, 43));
    check(tracker.zone() == PointerTracker::Zone::Toolbar, "y=43（热区内最后一像素）-> Toolbar");
    tracker.setPosition(QPointF(1000, 44));
    check(tracker.zone() == PointerTracker::Zone::Game, "y=44（热区外第一像素）-> Game");

    // ---- 3. 控件内坐标 -> 游戏窗口客户区 -> 屏幕物理 -> EIS 逻辑 ----
    std::printf("\n[3] 坐标映射（dest=2048x1152+180+0，源 1280x720，裁剪 左10 上20，"
                "游戏窗 (100,200)，EIS 缩放 1.25）\n");
    const QRect dest(180, 0, 2048, 1152);
    const QSize src(1280, 720);
    const QMargins crop(10, 20, 0, 0);
    const QRect gameRect(100, 200, 1280, 720);
    struct MapCase {
        QPoint local;
        QPoint expect;
    };
    const MapCase cases[] = {
        {QPoint(180, 0), QPoint(10, 20)},        // 画面左上角 = 裁剪偏移
        {QPoint(180 + 1024, 576), QPoint(650, 380)}, // 正中
        // 右下角：u=2047/2048 -> 1278.375 + 0.5 取整 = 1278（既有映射的取整行为，未改动）
        {QPoint(180 + 2047, 1151), QPoint(1288, 738)},
        {QPoint(5000, 5000), QPoint(1289, 739)},     // 黑边外 -> clamp 到边缘
    };
    for (const MapCase &item : cases) {
        const QPoint gameLocal = ws::input::gameLocalFromLocal(dest, src, crop, item.local);
        const QPointF physical = ws::input::gameLocalToScreenPhysical(gameRect, gameLocal);
        const QPointF logical = ws::input::physicalToLogical(physical, 1.25);
        const bool ok = gameLocal == item.expect;
        std::printf("  [%s] local=(%d,%d) -> gameLocal=(%d,%d) 期望 (%d,%d) -> 物理 (%.0f,%.0f)"
                    " -> EIS 逻辑 (%.2f,%.2f)\n",
                    ok ? "PASS" : "FAIL", item.local.x(), item.local.y(), gameLocal.x(),
                    gameLocal.y(), item.expect.x(), item.expect.y(), physical.x(), physical.y(),
                    logical.x(), logical.y());
        if (!ok) {
            ++g_failures;
        }
    }

    // ---- 4. --input=auto 在 portal 失败时是否真的回退 synthetic ----
    std::printf("\n[4] 后端回退（真 D-Bus + WS_PORTAL_FORCE_FAIL=1 模拟拒绝/缺失）\n");
    {
        QString detail;
        const bool available = PortalInput::portalAvailable(&detail);
        std::printf("  portal 可用性：%s（%s）\n", available ? "可用" : "不可用",
                    detail.toUtf8().constData());
    }
    PortalInput portal;
    QString portalError;
    bool sawFailed = false;
    bool sawStarted = false;
    QObject::connect(&portal, &PortalInput::failed, &portal,
                     [&](const QString &reason) {
                         portalError = reason;
                         sawFailed = true;
                     });
    QObject::connect(&portal, &PortalInput::started, &portal, [&] { sawStarted = true; });
    qputenv("WS_PORTAL_FORCE_FAIL", "1");
    portal.start(QString());
    QElapsedTimer wait;
    wait.start();
    while (!sawFailed && !sawStarted && wait.elapsed() < 5000) {
        pump(20);
    }
    qunsetenv("WS_PORTAL_FORCE_FAIL");
    check(sawFailed && !sawStarted, "WS_PORTAL_FORCE_FAIL=1 时 portal 报失败（不伪造成功）");
    std::printf("  portal 失败原因：%s\n", portalError.toUtf8().constData());

    const ws::input::Resolution fallback =
        ws::input::resolveBackend(QStringLiteral("auto"), false, portalError);
    std::printf("%s\n", fallback.log.toUtf8().constData());
    check(fallback.backend == ws::input::Backend::Synthetic, "--input=auto 失败后回退到 synthetic");

    const ws::input::Resolution explicitSynthetic =
        ws::input::resolveBackend(QStringLiteral("synthetic"), false, portalError);
    check(explicitSynthetic.backend == ws::input::Backend::Synthetic,
          "--input=synthetic 直接走合成路径");
    const ws::input::Resolution success =
        ws::input::resolveBackend(QStringLiteral("auto"), true, QString());
    check(success.backend == ws::input::Backend::Portal, "portal 成功时 auto 选择 portal");


    // ---- 5. EIS 缩放标定：候选集合 + 残差选优（假读数注入，不需要 portal）----
    std::printf("\n[5] EIS 缩放标定选优（假读数注入；物理屏 2560x1440，Qt 逻辑宽 2048，dpr=2.00）\n");
    {
        const QVector<double> candidates = ws::input::scaleCandidates(2.0, 2560, 2048);
        QStringList shown;
        for (const double candidate : candidates) {
            shown << QString::number(candidate, 'f', 4);
        }
        std::printf("  候选集合 = [%s]\n", shown.join(QStringLiteral(", ")).toUtf8().constData());
        check(candidates.contains(1.0) && candidates.contains(1.25) && candidates.contains(1.5)
                  && candidates.contains(2.0),
              "候选集合含 dpr/1.0/1.25/1.5/2.0/物理-逻辑（本机 dpr=2.0 时 2560/2048=1.25 去重）");
        check(candidates.size() == 4,
              "候选去重：2.0/1.0/1.25/1.5，物理-逻辑 1.25 与 dpr 2.0 各自去重 -> 4 个");

        struct FakeCase {
            const char *name;
            double trueScale;
            QPointF jitter;
            double expectScale;
            bool expectOk;
        };
        const FakeCase fakeCases[] = {
            {"真值 1.25（+1px 读数噪声）", 1.25, QPointF(1, -1), 1.25, true},
            {"真值 2.00", 2.00, QPointF(), 2.00, true},
            {"真值 1.00", 1.00, QPointF(), 1.00, true},
            {"真值 1.50", 1.50, QPointF(), 1.50, true},
            {"真值 1.333（不在候选集合）", 1.3333, QPointF(), 0.0, false},
        };
        const QPointF probes[2] = {QPointF(256, 144), QPointF(921, 518)};
        bool firstCase = true;
        for (const FakeCase &item : fakeCases) {
            QVector<ws::input::ScaleSample> samples;
            for (const QPointF &probe : probes) {
                ws::input::ScaleSample sample;
                sample.logical = probe;
                sample.physical = ws::input::logicalToPhysical(probe, item.trueScale) + item.jitter;
                samples.append(sample);
            }
            const ws::input::ScaleChoice choice = ws::input::selectScale(candidates, samples, 2.0);
            const bool ok = item.expectOk
                                ? (qAbs(choice.scale - item.expectScale) < 1e-6 && choice.residual <= 2.0)
                                : (choice.scale == 0.0);
            std::printf("  [%s] %s -> 选中 %.4f（残差 %.2f px）\n", ok ? "PASS" : "FAIL", item.name,
                        choice.scale, choice.residual);
            if (!ok) {
                ++g_failures;
            }
            if (firstCase) {
                // 与真机日志同格式：每个候选的"期望/实际/残差"（真机由 PointerTracker 打印）。
                firstCase = false;
                const ws::input::ScaleSample &far = samples.last();
                for (int i = 0; i < candidates.size(); ++i) {
                    const QPointF expected =
                        ws::input::logicalToPhysical(far.logical, candidates.at(i));
                    std::printf(
                        "    [input] 标定候选[%d/%d] scale=%.4f 期望=(%.0f,%.0f) 实际=(%.0f,%.0f) "
                        "残差=%.2f px%s\n",
                        i + 1, int(candidates.size()), candidates.at(i), expected.x(),
                        expected.y(),
                        far.physical.x(), far.physical.y(),
                        ws::input::scaleResidual(samples, candidates.at(i)),
                        qAbs(candidates.at(i) - choice.scale) < 1e-9 ? "  <- 选中" : "");
                }
            }
        }
    }

    // ---- 6. PortalInput 反复 start/stop：50 次析构不崩（不需要 portal 授权）----
    std::printf("\n[6] PortalInput 反复 start/stop（失败路径压力，不连 portal）\n");
    {
        qputenv("WS_PORTAL_FORCE_FAIL", "1");
        bool neverActive = true;
        for (int i = 0; i < 50; ++i) {
            PortalInput portal;
            portal.start(QString());
            if (i % 10 == 0) {
                pump(1); // 让 singleShot(0) 的失败回调真的跑一次
            }
            portal.stop();
            portal.stop(); // 幂等：重复 stop 不能崩
            neverActive = neverActive && !portal.isActive();
        }
        // 第二条路径：start 之后**不** stop，直接析构（析构里必须自己收敛）。
        for (int i = 0; i < 50; ++i) {
            PortalInput portal;
            portal.start(QString());
            if (i % 20 == 0) {
                pump(1);
            }
        }
        qunsetenv("WS_PORTAL_FORCE_FAIL");
        check(neverActive, "50 次 start/stop + 50 次 start/析构 全部走失败路径且从未伪报 Active");
        std::printf("  压力用例完成：100 次生命周期，进程仍存活\n");
    }

    // ---- 7. --input-trace 行格式（合成数据，与真机输出同一实现）----
    std::printf("\n[7] --input-trace 行格式（合成数据；真机每 30 次搬指针打一行）\n");
    {
        const QString gameLine = ws::input::formatPointerTrace(
            QPointF(939, 964), false, QPoint(178, 193), QPointF(751.2, 771.2), QPointF(938, 963), 1.25);
        std::printf("  %s\n", gameLine.toUtf8().constData());
        check(gameLine.contains(QStringLiteral("虚拟光标=(939,964)"))
                  && gameLine.contains(QStringLiteral("模式=game"))
                  && gameLine.contains(QStringLiteral("gameLocal=(178,193)"))
                  && gameLine.contains(QStringLiteral("残差=(-1,-1)")),
              "trace 行含 虚拟光标/模式/gameLocal/EIS目标/残差");
        const QString toolbarLine = ws::input::formatPointerTrace(
            QPointF(1000, 20), true, QPoint(), QPointF(800, 16), QPointF(-1, -1), 1.25);
        std::printf("  %s\n", toolbarLine.toUtf8().constData());
        check(toolbarLine.contains(QStringLiteral("模式=toolbar"))
                  && toolbarLine.contains(QStringLiteral("gameLocal=-"))
                  && toolbarLine.contains(QStringLiteral("(不可读)")),
              "工具栏模式 gameLocal=-；指针读不到时明确写 (不可读)");
    }

    std::printf("\n%s input-selftest（%d 项失败）\n", g_failures ? "FAIL" : "PASS", g_failures);
    std::fflush(stdout);
    return g_failures == 0 ? 0 : 1;
}

int ws::runEisSelftest()
{
    std::printf("=== ws --eis-selftest（portal RemoteDesktop.ConnectToEIS + libei 端到端）===\n");
    g_failures = 0;

    QString detail;
    const bool available = PortalInput::portalAvailable(&detail);
    std::printf("[1] portal 可用性：%s（%s）\n", available ? "可用" : "不可用",
                detail.toUtf8().constData());
    if (!available) {
        std::printf("VERDICT: SKIP —— 本机没有可用的 RemoteDesktop.ConnectToEIS\n");
        return 77;
    }

    QScreen *screen = QGuiApplication::primaryScreen();
    const double dpr = screen ? qMax(1.0, screen->devicePixelRatio()) : 1.0;
    std::printf("[2] Qt 视图：屏幕 Qt 逻辑 %dx%d devicePixelRatio=%.2f\n",
                screen ? screen->geometry().width() : 0,
                screen ? screen->geometry().height() : 0, dpr);

    EisProbeWindow window;
    window.setGeometry(screen ? screen->geometry() : QRect(0, 0, 1280, 720));
    window.showFullScreen();
    pump(400);
    const unsigned long winId = static_cast<unsigned long>(window.winId());
    std::printf("    接收窗 0x%lx 几何=%dx%d+%d+%d（全屏，保证 XQueryPointer 读数新鲜）\n", winId,
                window.width(), window.height(), window.x(), window.y());

    PointerTracker tracker;
    QString trackerError;
    if (!tracker.open(&trackerError)) {
        std::printf("VERDICT: FAIL —— %s\n", trackerError.toUtf8().constData());
        return 1;
    }

    PortalInput portal;
    bool started = false;
    bool failed = false;
    QString failure;
    QObject::connect(&portal, &PortalInput::started, &portal, [&] { started = true; });
    QObject::connect(&portal, &PortalInput::failed, &portal, [&](const QString &reason) {
        failure = reason;
        failed = true;
    });

    std::printf("[3] 启动 portal（CreateSession -> SelectDevices -> Start -> ConnectToEIS）\n");
    std::printf("    >>> 若系统弹出「远程桌面/共享屏幕」授权框，请在 180 秒内点【允许 / Share】 <<<\n");
    std::fflush(stdout);
    portal.start(QString());

    QElapsedTimer clock;
    clock.start();
    int lastNote = -1;
    while (!started && !failed && clock.elapsed() < 180000) {
        pump(50);
        const int second = int(clock.elapsed() / 1000);
        if (second / 15 != lastNote / 15) {
            lastNote = second;
            std::printf("    [等待批准] 已等待 %d 秒 ...\n", second);
            std::fflush(stdout);
        }
    }

    if (!started) {
        std::printf("\n[4] portal 未就绪：%s\n",
                    failed ? failure.toUtf8().constData() : "等待 180 秒超时（未点【允许】）");
        std::printf("    端到端未验证，需要人工点允许后复测（本工具不伪造成功）。\n");
        std::printf("VERDICT: UNVERIFIED —— portal 未获批准\n");
        return 2;
    }

    std::printf("\n[4] portal 已就绪：会话=%s 能力=[%s]\n",
                portal.sessionHandle().toUtf8().constData(),
                portal.capabilities().join(QStringLiteral(", ")).toUtf8().constData());

    // ---- 缩放标定 ----
    double residual = 0.0;
    const double scale = tracker.calibrateScale(&portal, &residual);
    if (scale > 0.0) {
        std::printf("[5] EIS 逻辑/物理缩放标定 = %.4f（残差 %.2f px）\n", scale, residual);
        portal.setLogicalScale(scale);
    } else {
        std::printf("[5] 标定失败（读数不可信），按 1.0 继续\n");
        portal.setLogicalScale(1.0);
    }

    // ---- 注入一次 motion，看接收窗收到的坐标 ----
    const QSize root = tracker.screenSize();
    const QPointF targetPhysical(root.width() / 2.0, root.height() / 2.0);
    const QPointF targetLogical = ws::input::physicalToLogical(targetPhysical, portal.logicalScale());
    std::printf("[6] 注入绝对 motion：目标物理 (%.0f,%.0f) -> EIS 逻辑 (%.2f,%.2f)\n",
                targetPhysical.x(), targetPhysical.y(), targetLogical.x(), targetLogical.y());
    if (!portal.moveTo(targetLogical.x(), targetLogical.y())) {
        std::printf("VERDICT: FAIL —— moveTo 返回失败（设备未处于 emulating？）\n");
        return 1;
    }
    pump(200);
    const QPointF landed = tracker.queryPointer();
    std::printf("    XQueryPointer = (%.0f,%.0f)  接收窗 motion=%d 首个=(%d,%d)\n", landed.x(),
                landed.y(), window.motions, window.firstMotion.x(), window.firstMotion.y());
    check(window.motions > 0, "测试窗收到了真实 MotionNotify（合成器派发，不是 XSendEvent）");
    check(nearly(landed.x(), targetPhysical.x(), 2.0) && nearly(landed.y(), targetPhysical.y(), 2.0),
          "XQueryPointer 落点与目标一致（误差 <=2px）");

    // ---- 注入一次左键（仅自检；主链路物理点击本身就落在游戏窗上）----
    const int kBtnLeft = 0x110; // linux/input-event-codes.h: BTN_LEFT
    const int pressesBefore = window.presses;
    portal.button(kBtnLeft, true);
    pump(120);
    portal.button(kBtnLeft, false);
    pump(120);
    std::printf("[7] 注入 BTN_LEFT：接收窗 press=%d（新增 %d）release=%d 按下位置=(%d,%d)"
                " buttons=0x%x\n",
                window.presses, window.presses - pressesBefore, window.releases,
                window.pressPos.x(), window.pressPos.y(), window.pressMask);
    check(window.presses > pressesBefore, "测试窗收到了真实 ButtonPress");
    check(window.releases > 0, "测试窗收到了真实 ButtonRelease");

    portal.stop();
    tracker.close();
    std::printf("\n%s eis-selftest（%d 项失败）\n", g_failures ? "FAIL" : "PASS", g_failures);
    std::fflush(stdout);
    return g_failures == 0 ? 0 : 1;
}
