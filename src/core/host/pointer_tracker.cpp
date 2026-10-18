#include "pointer_tracker.h"

#include "portal_input.h"

#include "input_mapping.h"

#include <QElapsedTimer>
#include <QGuiApplication>
#include <QLineF>
#include <QScreen>

#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>

#include <cstdio>

namespace {
void sleepMs(int ms)
{
    struct timespec ts {
        0, ms * 1000L * 1000L
    };
    nanosleep(&ts, nullptr);
}

//! 标定容差：物理像素。> 2px 说明这个候选不是缩放值。
constexpr double kScaleTolerancePx = 2.0;
//! 候选里最大可能缩放（决定探针点要往里收多少，保证期望落点仍在屏内）。
constexpr double kMaxCandidate = 2.0;
} // namespace

PointerTracker::PointerTracker(QObject *parent)
    : QObject(parent)
{
}

PointerTracker::~PointerTracker()
{
    close();
}

bool PointerTracker::open(QString *error)
{
    if (m_dpy) {
        return true;
    }
    m_dpy = XOpenDisplay(nullptr);
    if (!m_dpy) {
        if (error) {
            *error = QStringLiteral("无法打开 X Display（虚拟光标需要独立 X 连接）");
        }
        return false;
    }
    int eventBase = 0;
    int errorBase = 0;
    if (!XQueryExtension(m_dpy, "XInputExtension", &m_xiOpcode, &eventBase, &errorBase)) {
        if (error) {
            *error = QStringLiteral("X 服务器没有 XInputExtension（XInput2 原始事件不可用）");
        }
        close();
        return false;
    }
    int major = 2;
    int minor = 2;
    if (XIQueryVersion(m_dpy, &major, &minor) != Success) {
        if (error) {
            *error = QStringLiteral("XIQueryVersion 失败（需要 XInput 2.2）");
        }
        close();
        return false;
    }
    m_root = DefaultRootWindow(m_dpy);

    unsigned char mask[XIMaskLen(XI_LASTEVENT)] = {0};
    XISetMask(mask, XI_RawMotion);
    XISetMask(mask, XI_RawButtonPress);
    XISetMask(mask, XI_RawButtonRelease);
    XIEventMask eventMask;
    eventMask.deviceid = XIAllMasterDevices;
    eventMask.mask_len = sizeof(mask);
    eventMask.mask = mask;
    const Status status = XISelectEvents(m_dpy, m_root, &eventMask, 1);
    XFlush(m_dpy);
    if (status != Success) {
        if (error) {
            *error = QStringLiteral("XISelectEvents(XI_RawMotion) 失败（status=%1）").arg(int(status));
        }
        close();
        return false;
    }

    const int screen = DefaultScreen(m_dpy);
    m_screen = QSize(DisplayWidth(m_dpy, screen), DisplayHeight(m_dpy, screen));
    const QPointF pointer = queryPointer();
    if (pointer.x() >= 0) {
        m_pos = pointer;
    }
    updateZone();
    return true;
}

void PointerTracker::close()
{
    if (m_dpy) {
        XCloseDisplay(m_dpy);
        m_dpy = nullptr;
    }
    m_root = 0;
}

int PointerTracker::fd() const
{
    return m_dpy ? ConnectionNumber(m_dpy) : -1;
}

void PointerTracker::setScreenSize(const QSize &physical)
{
    if (physical.isValid() && !physical.isEmpty()) {
        m_screen = physical;
    }
}

void PointerTracker::setPosition(const QPointF &physical)
{
    QPointF next = physical;
    if (!m_screen.isEmpty()) {
        next = QPointF(qBound(0.0, next.x(), double(m_screen.width() - 1)),
                       qBound(0.0, next.y(), double(m_screen.height() - 1)));
    }
    if (next != m_pos) {
        m_pos = next;
    }
    updateZone();
}

void PointerTracker::setHotZone(const QRectF &screenRect, bool enabled)
{
    m_hotZone = screenRect;
    m_hotZoneEnabled = enabled;
    updateZone();
}

PointerTracker::Zone PointerTracker::zoneFor(const QPointF &pos) const
{
    if (!m_hotZoneEnabled || !m_hotZone.isValid()) {
        return Zone::Game;
    }
    // 与 RenderGLWidget 的工具栏命中测试保持一致：QRect 语义（右下边界开区间）。
    return m_hotZone.toAlignedRect().contains(pos.toPoint()) ? Zone::Toolbar : Zone::Game;
}

void PointerTracker::updateZone()
{
    const Zone zone = zoneFor(m_pos);
    if (zone != m_zone) {
        m_zone = zone;
        emit zoneChanged(zone);
    }
}

QPointF PointerTracker::applyDelta(const QPointF &delta)
{
    QPointF next = m_pos + delta;
    if (!m_screen.isEmpty()) {
        next = QPointF(qBound(0.0, next.x(), double(m_screen.width() - 1)),
                       qBound(0.0, next.y(), double(m_screen.height() - 1)));
    }
    if (next != m_pos) {
        m_pos = next;
        emit moved(m_pos);
    }
    updateZone();
    return m_pos;
}

QPointF PointerTracker::flush()
{
    const QPointF pending = m_pending;
    m_pending = QPointF();
    if (pending.isNull()) {
        return m_pos;
    }
    return applyDelta(pending);
}

int PointerTracker::drain()
{
    if (!m_dpy) {
        return 0;
    }
    int handled = 0;
    while (XPending(m_dpy) > 0) {
        XEvent event;
        XNextEvent(m_dpy, &event);
        if (event.type != GenericEvent) {
            continue;
        }
        XGenericEventCookie *cookie = &event.xcookie;
        if (cookie->extension != m_xiOpcode || !XGetEventData(m_dpy, cookie)) {
            continue;
        }
        if (cookie->evtype == XI_RawMotion) {
            auto *raw = static_cast<XIRawEvent *>(cookie->data);
            double dx = 0.0;
            double dy = 0.0;
            for (int axis = 0; axis < raw->valuators.mask_len * 8 && axis < 2; ++axis) {
                if (!XIMaskIsSet(raw->valuators.mask, axis)) {
                    continue;
                }
                // raw 事件里 raw_values 就是「未加速的原始增量」；个别服务器只填 value。
                const double delta = raw->raw_values ? raw->raw_values[axis]
                                                    : raw->valuators.values[axis];
                if (axis == 0) {
                    dx += delta;
                } else {
                    dy += delta;
                }
            }
            m_pending += QPointF(dx, dy);
            ++handled;
            ++m_rawEvents;
        } else if (cookie->evtype == XI_RawButtonPress || cookie->evtype == XI_RawButtonRelease) {
            ++handled; // 按钮本身由物理设备直投游戏，这里只计数（诊断用）
        }
        XFreeEventData(m_dpy, cookie);
    }
    return handled;
}

QPointF PointerTracker::queryPointer() const
{
    if (!m_dpy) {
        return QPointF(-1, -1);
    }
    Window rootReturn = 0;
    Window childReturn = 0;
    int rootX = 0;
    int rootY = 0;
    int winX = 0;
    int winY = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(m_dpy, m_root, &rootReturn, &childReturn, &rootX, &rootY, &winX, &winY,
                       &mask)) {
        return QPointF(-1, -1);
    }
    return QPointF(rootX, rootY);
}

QRect PointerTracker::windowGeometry(unsigned long winId) const
{
    if (!m_dpy || winId == 0) {
        return QRect();
    }
    Window rootReturn = 0;
    int x = 0;
    int y = 0;
    unsigned int width = 0;
    unsigned int height = 0;
    unsigned int border = 0;
    unsigned int depth = 0;
    if (!XGetGeometry(m_dpy, Window(winId), &rootReturn, &x, &y, &width, &height, &border, &depth)) {
        return QRect();
    }
    int rootX = 0;
    int rootY = 0;
    Window child = 0;
    if (!XTranslateCoordinates(m_dpy, Window(winId), m_root, 0, 0, &rootX, &rootY, &child)) {
        return QRect();
    }
    return QRect(rootX, rootY, int(width), int(height));
}

bool PointerTracker::pumpUntilPointerSettled(PortalInput *portal, int timeoutMs)
{
    if (!m_dpy) {
        return false;
    }
    QElapsedTimer clock;
    clock.start();
    QPointF previous(-1, -1);
    int stable = 0;
    while (clock.elapsed() < timeoutMs) {
        // ei_dispatch(0)：合成器側的确认/帧事件必须被派发，否则 EIS 缓冲区会堵住新的 motion。
        // 这里**故意**不跑 Qt 事件循环：标定期间若派发 Qt 定时器/notifier，宿主可能被嵌套
        // 拆掉（stop() -> m_portal.reset()），标定就会踩到已释放对象（DEBT-002 的同源重入）。
        if (portal) {
            portal->pumpOnce();
        }
        XSync(m_dpy, False);
        while (XPending(m_dpy) > 0) { // 读掉自己的队列，避免 XI2 原始事件堆积
            XEvent event;
            XNextEvent(m_dpy, &event);
        }
        const QPointF now = queryPointer();
        if (now.x() >= 0.0 && previous.x() >= 0.0 && qAbs(now.x() - previous.x()) < 1.0
            && qAbs(now.y() - previous.y()) < 1.0) {
            if (++stable >= 2) {
                return true; // 连续两个采样不动 = 落点已稳定
            }
        } else {
            stable = 0;
        }
        previous = now;
        sleepMs(3);
    }
    return false;
}

double PointerTracker::calibrateScale(PortalInput *portal, double *residual, int *candidateCount)
{
    if (residual) {
        *residual = 0.0;
    }
    if (candidateCount) {
        *candidateCount = 0;
    }
    if (!m_dpy || !portal || !portal->isActive()) {
        return 0.0;
    }

    // 候选集合：Qt 的 dpr、1.0/1.25/1.5/2.0、"物理宽/逻辑宽"。本机实测 dpr 会随会话在
    // 1.25 与 2.00 之间变化，因此绝不能假定常量。
    const QSize screen = m_screen.isEmpty() ? QSize(1920, 1080) : m_screen;
    QScreen *qtScreen = QGuiApplication::primaryScreen();
    const double dpr = qtScreen ? qMax(1.0, qtScreen->devicePixelRatio()) : 1.0;
    const int logicalWidth = qtScreen ? qtScreen->geometry().width() : 0;
    const QVector<double> candidates =
        ws::input::scaleCandidates(dpr, screen.width(), logicalWidth);
    if (candidateCount) {
        *candidateCount = candidates.size();
    }
    std::fprintf(stderr,
                 "[input] EIS 标定开始：物理屏 %dx%d，Qt 逻辑宽 %d，dpr=%.2f，候选 %d 个\n",
                 screen.width(), screen.height(), logicalWidth, dpr, int(candidates.size()));
    std::fflush(stderr);

    // 两个探针点（逻辑坐标）。除以 kMaxCandidate 保证候选里最大的缩放也落在屏内。
    const QPointF probes[2] = {
        QPointF(screen.width() * 0.20 / kMaxCandidate, screen.height() * 0.20 / kMaxCandidate),
        QPointF(screen.width() * 0.72 / kMaxCandidate, screen.height() * 0.72 / kMaxCandidate)};
    QVector<ws::input::ScaleSample> samples;
    for (const QPointF &probe : probes) {
        if (!portal->moveTo(probe.x(), probe.y())) {
            std::fprintf(stderr, "[input] 标定失败：moveTo(%.0f,%.0f) 返回失败（设备未 emulating？）\n",
                         probe.x(), probe.y());
            return 0.0;
        }
        if (!pumpUntilPointerSettled(portal, 200)) {
            std::fprintf(stderr,
                         "[input] 标定失败：注入逻辑点 (%.0f,%.0f) 后 200ms 内指针未停稳"
                         "（XQueryPointer 读不到落点）\n",
                         probe.x(), probe.y());
            return 0.0;
        }
        const QPointF landed = queryPointer();
        if (landed.x() < 0.0) {
            std::fprintf(stderr, "[input] 标定失败：XQueryPointer 返回不可用坐标\n");
            return 0.0;
        }
        ws::input::ScaleSample sample;
        sample.logical = probe;
        sample.physical = landed;
        samples.append(sample);
        std::fprintf(stderr, "[input] 标定读数：注入逻辑 (%.0f,%.0f) -> 实测物理 (%.0f,%.0f)\n",
                     probe.x(), probe.y(), landed.x(), landed.y());
    }

    const ws::input::ScaleChoice choice =
        ws::input::selectScale(candidates, samples, kScaleTolerancePx);
    // 每个候选都打一行"期望/实际/残差"，失败时用户能看到到底差多少（不是"静默按 1.0"）。
    const ws::input::ScaleSample &far = samples.last();
    for (int i = 0; i < candidates.size(); ++i) {
        const double candidate = candidates.at(i);
        const QPointF expected = ws::input::logicalToPhysical(far.logical, candidate);
        const double worst = ws::input::scaleResidual(samples, candidate);
        const bool chosen = choice.scale > 0.0 && qAbs(candidate - choice.scale) < 1e-9;
        std::fprintf(stderr,
                     "[input] 标定候选[%d/%d] scale=%.4f 期望=(%.0f,%.0f) 实际=(%.0f,%.0f) "
                     "残差=%.2f px%s\n",
                     i + 1, int(candidates.size()), candidate, expected.x(), expected.y(),
                     far.physical.x(), far.physical.y(), worst, chosen ? "  <- 选中" : "");
    }
    std::fflush(stderr);

    if (residual) {
        *residual = choice.residual;
    }
    return choice.scale; // 0 = 全部候选都超容差
}
