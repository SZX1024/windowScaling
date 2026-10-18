#include "capture.h"
#include "injector.h"
#include "scaling_view.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QPainter>
#include <QScreen>
#include <QSocketNotifier>
#include <QSurfaceFormat>
#include <QThread>
#include <QTimer>
#include <QVector>

#include <atomic>
#include <csignal>
#include <cstdio>

static std::atomic<bool> g_quit{false};

static void handleSignal(int)
{
    g_quit.store(true);
}

struct Options {
    bool list{false};
    bool selftest{false};
    QString window;
};

static Options parseArgs(const QStringList &args)
{
    Options o;
    for (int i = 0; i < args.size(); ++i) {
        if (args.at(i) == QLatin1String("--list")) {
            o.list = true;
        } else if (args.at(i) == QLatin1String("--selftest")) {
            o.selftest = true;
        } else if (args.at(i) == QLatin1String("--window") && i + 1 < args.size()) {
            o.window = args.at(++i);
        }
    }
    return o;
}

static void printWindows(X11CaptureEngine &cap)
{
    std::printf("%-14s %-34s %-22s %-20s %s\n", "ID", "TITLE", "CLASS", "GEOMETRY", "VIEWABLE");
    for (const auto &w : cap.listWindows()) {
        QString t = w.title;
        if (t.size() > 32) {
            t = t.left(30) + QStringLiteral("..");
        }
        const QString geo = QStringLiteral("%1x%2+%3+%4").arg(w.width).arg(w.height).arg(w.x).arg(w.y);
        std::printf("0x%-12lx %-34s %-22s %-20s %s\n", w.id, t.toUtf8().constData(),
                    w.winClass.toUtf8().constData(), geo.toUtf8().constData(),
                    w.isViewable ? "yes" : "no");
    }
    std::fflush(stdout);
}

static unsigned long parseWinSpec(const QString &spec, bool *ok)
{
    const QString t = spec.trimmed();
    *ok = false;
    if (t.startsWith(QLatin1String("0x"), Qt::CaseInsensitive)) {
        return t.mid(2).toULong(ok, 16);
    }
    if (!t.isEmpty() && t.at(0).isDigit()) {
        return t.toULong(ok, 10);
    }
    return 0;
}

static bool usableWindow(const XWindowItem &w, const QSize &screen)
{
    if (!w.isViewable || w.width < 640 || w.height < 400) {
        return false;
    }
    if (w.width >= screen.width() && w.height >= screen.height()) {
        return false;
    }
    const QString c = w.winClass.toLower();
    return !w.title.trimmed().isEmpty() || c.contains(QLatin1String("wine"))
           || c.contains(QLatin1String("proton"));
}

static unsigned long autoPickWindow(X11CaptureEngine &cap)
{
    const auto wins = cap.listWindows();
    const QSize screen = QGuiApplication::primaryScreen()->geometry().size();
    const unsigned long active = cap.getActiveWindow();
    unsigned long best = 0;
    long long bestArea = 0;
    for (const auto &w : wins) {
        if (!usableWindow(w, screen)) {
            continue;
        }
        if (active && w.id == active) {
            return active;
        }
        const long long area = qint64(w.width) * qint64(w.height);
        if (area > bestArea) {
            bestArea = area;
            best = w.id;
        }
    }
    return best;
}

static QVector<QRgb> samplePoints(const QImage &img)
{
    QVector<QRgb> out;
    if (img.isNull() || img.width() < 17 || img.height() < 17) {
        return out;
    }
    for (int gy = 1; gy <= 16; ++gy) {
        for (int gx = 1; gx <= 16; ++gx) {
            out.append(img.pixel(img.width() * gx / 17, img.height() * gy / 17));
        }
    }
    return out;
}

static void applyOverlayFlags(QWidget &w)
{
    w.setWindowFlags(Qt::Window | Qt::BypassWindowManagerHint | Qt::WindowStaysOnTopHint
                     | Qt::WindowDoesNotAcceptFocus);
}

class TestTarget : public QWidget {
public:
    TestTarget()
    {
        setWindowTitle(QStringLiteral("p0-selftest-target"));
        resize(480, 320);
        auto *t = new QTimer(this);
        connect(t, &QTimer::timeout, this, [this] {
            m_phase += 9;
            update();
        });
        t->start(16);
    }

protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter p(this);
        p.fillRect(rect(), QColor((m_phase * 7) % 256, 24, 48));
        for (int sx = -(m_phase % 48); sx < width(); sx += 48) {
            p.fillRect(QRect(sx, 0, 24, height()), QColor(70, 70, 130));
        }
        p.fillRect(QRect((m_phase * 3) % (width() - 40), 30, 40, 40), QColor(250, 220, 40));
        p.drawText(20, 20, QStringLiteral("p0 selftest %1").arg(m_phase));
    }

private:
    int m_phase{0};
};

static void wireInput(ScalingView &view, Injector &inj, QObject *ctx, bool &cleaned,
                      const std::function<void()> &cleanup)
{
    ScalingGLWidget *gl = view.gl();
    QObject::connect(gl, &ScalingGLWidget::pointerMoved, ctx,
                     [&inj](const QPoint &p, unsigned int s) { inj.motion(p, s); });
    QObject::connect(gl, &ScalingGLWidget::pointerButton, ctx,
                     [&inj](int b, bool down, const QPoint &p, unsigned int s) {
                         inj.button(b, down, p, s);
                     });
    QObject::connect(gl, &ScalingGLWidget::pointerWheel, ctx,
                     [&inj](int n, bool up, const QPoint &p, unsigned int s) {
                         inj.wheel(n, up, p, s);
                     });
    QObject::connect(&inj, &Injector::escPressed, ctx, &QCoreApplication::quit);
    QObject::connect(&inj, &Injector::hudToggleRequested, ctx, [gl] {
        gl->setHudVisible(!gl->hudVisible());
    });
    QObject::connect(qApp, &QCoreApplication::aboutToQuit, ctx, [&cleaned, cleanup] {
        if (!cleaned) {
            cleaned = true;
            cleanup();
        }
    });
}

static int runSelftest()
{
    TestTarget target;
    target.move(80, 80);
    target.show();
    for (int i = 0; i < 30; ++i) {
        QCoreApplication::processEvents();
        QThread::msleep(10);
    }

    X11CaptureEngine cap;
    const unsigned long id = static_cast<unsigned long>(target.winId());
    if (!cap.open(nullptr) || !cap.setTargetWindow(id)) {
        std::printf("FAIL selftest: cannot capture test window 0x%lx\n", id);
        return 1;
    }
    Injector inj;
    inj.open();
    inj.setTarget(id, cap.targetRect());
    const bool grabbed = inj.grabKeys();
    const int grabErr = inj.takeError();
    inj.pressBelow();
    inj.focusGame();

    ScalingView view;
    applyOverlayFlags(view);
    view.setGeometry(QGuiApplication::primaryScreen()->geometry());
    view.show();

    bool cleaned = false;
    const auto cleanup = [&] {
        inj.releaseBelow();
        inj.close();
        cap.close();
    };
    int painted = 0;
    QObject::connect(view.gl(), &ScalingGLWidget::framePainted, &view, [&painted] { ++painted; });

    QVector<QRgb> first;
    QVector<QRgb> last;
    int captured = 0;
    qint64 usum = 0;
    QElapsedTimer total;
    total.start();
    QTimer tick;
    tick.setTimerType(Qt::PreciseTimer);
    tick.setInterval(16);
    QObject::connect(&tick, &QTimer::timeout, &tick, [&] {
        QElapsedTimer t;
        t.start();
        const QImage img = cap.captureFrame();
        const qint64 us = t.nsecsElapsed() / 1000;
        if (img.isNull()) {
            return;
        }
        ++captured;
        usum += us;
        if (first.isEmpty()) {
            first = samplePoints(img);
        }
        last = samplePoints(img);
        view.setFrame(img.convertToFormat(QImage::Format_RGBA8888), us);
    });
    tick.start();
    QTimer quitTimer;
    quitTimer.setSingleShot(true);
    QObject::connect(&quitTimer, &QTimer::timeout, qApp, &QCoreApplication::quit);
    quitTimer.start(3000);
    QTimer guard;
    QObject::connect(&guard, &QTimer::timeout, [] {
        if (g_quit.load()) {
            QCoreApplication::quit();
        }
    });
    guard.start(150);
    QCoreApplication::exec();

    const double secs = total.elapsed() / 1000.0;
    int differing = 0;
    for (int i = 0; i < first.size() && i < last.size(); ++i) {
        differing += first.at(i) != last.at(i) ? 1 : 0;
    }
    const bool diff = !first.isEmpty() && first != last;
    const bool pass = captured > 0 && painted > 0 && diff && secs >= 2.5;
    if (!cleaned) {
        cleaned = true;
        cleanup();
    }
    if (getenv("P0_DUMP")) {
        view.gl()->grabFramebuffer().save(QString::fromUtf8(getenv("P0_DUMP")));
    }
    view.hide();
    target.hide();

    std::printf("selftest: captured=%d painted=%d avg_capture=%.3f ms window=%.2f s diff_points=%d/%d "
                "escgrab=%d xerror=%d\n",
                captured, painted, captured ? double(usum) / captured / 1000.0 : 0.0, secs,
                differing, int(first.size()), grabbed ? 1 : 0, grabErr);
    std::printf("%s selftest: frames=%d fps=%.1f diff=%s\n", pass ? "PASS" : "FAIL", captured,
                secs > 0 ? captured / secs : 0.0, diff ? "yes" : "no");
    std::fflush(stdout);
    return pass ? 0 : 1;
}

static int runScaling(const Options &opt)
{
    X11CaptureEngine cap;
    if (!cap.open(nullptr)) {
        std::fprintf(stderr, "cannot open X display\n");
        return 1;
    }
    unsigned long id = 0;
    if (!opt.window.isEmpty()) {
        bool ok = false;
        id = parseWinSpec(opt.window, &ok);
        if (!ok) {
            id = cap.findWindowByTitle(opt.window);
        }
    } else {
        id = autoPickWindow(cap);
    }
    if (!id || !cap.setTargetWindow(id)) {
        std::fprintf(stderr, "no usable target window (id=0x%lx)\n", id);
        printWindows(cap);
        cap.close();
        return 2;
    }
    std::printf("target: 0x%lx '%s' [%s] %dx%d+%d+%d\n", id,
                cap.getWindowTitle(id).toUtf8().constData(),
                cap.getWindowClass(id).toUtf8().constData(), cap.targetRect().width(),
                cap.targetRect().height(), cap.targetRect().x(), cap.targetRect().y());

    Injector inj;
    if (!inj.open()) {
        std::fprintf(stderr, "cannot open injector display\n");
        cap.close();
        return 1;
    }
    inj.setTarget(id, cap.targetRect());

    ScalingView view;
    applyOverlayFlags(view);
    const QRect screen = QGuiApplication::primaryScreen()->geometry();
    view.setGeometry(screen);
    view.setWindowTitle(QStringLiteral("windowScaling P0"));
    view.show();
    inj.restackAbove(static_cast<unsigned long>(view.winId()));
    inj.pressBelow();
    inj.grabKeys();
    inj.focusGame();

    bool cleaned = false;
    const auto cleanup = [&] {
        inj.releaseBelow();
        inj.close();
        cap.close();
    };
    QSocketNotifier notifier(inj.fd(), QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, &inj, [&inj] { inj.drain(); });

    QTimer frame;
    frame.setTimerType(Qt::PreciseTimer);
    frame.setInterval(16);
    QObject::connect(&frame, &QTimer::timeout, &frame, [&] {
        if (!cap.isTargetAlive()) {
            std::fprintf(stderr, "target window gone, exiting\n");
            QCoreApplication::quit();
            return;
        }
        const QRect rect = cap.targetRect();
        if (rect != inj.gameRect()) {
            inj.setTarget(id, rect);
        }
        QElapsedTimer t;
        t.start();
        const QImage img = cap.captureFrame();
        if (img.isNull()) {
            return;
        }
        view.setFrame(img.convertToFormat(QImage::Format_RGBA8888), t.nsecsElapsed() / 1000);
    });
    frame.start();

    QTimer focus;
    QObject::connect(&focus, &QTimer::timeout, &focus, [&inj] {
        inj.focusGame();
        inj.drain();
    });
    focus.start(500);
    QTimer guard;
    QObject::connect(&guard, &QTimer::timeout, &guard, [] {
        if (g_quit.load()) {
            QCoreApplication::quit();
        }
    });
    guard.start(150);
    wireInput(view, inj, &inj, cleaned, cleanup);

    std::printf("overlay: %dx%d  game keeps focus, Esc exits\n", screen.width(), screen.height());
    std::fflush(stdout);
    QCoreApplication::exec();
    if (!cleaned) {
        cleaned = true;
        cleanup();
    }
    return 0;
}

int main(int argc, char **argv)
{
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setSwapInterval(1);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("p0-scaling"));
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);
    std::signal(SIGHUP, handleSignal);

    const Options opt = parseArgs(QCoreApplication::arguments());
    if (opt.list) {
        X11CaptureEngine cap;
        if (!cap.open(nullptr)) {
            std::fprintf(stderr, "cannot open X display\n");
            return 1;
        }
        printWindows(cap);
        cap.close();
        return 0;
    }
    return opt.selftest ? runSelftest() : runScaling(opt);
}
