#include "pointer_tracker.h"

#include "portal_input.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLineF>

#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>

#include <cstdio>

namespace {
void pump(Display *dpy, int ms)
{
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        while (dpy && XPending(dpy) > 0) {
            XEvent event;
            XNextEvent(dpy, &event);
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 2);
        struct timespec ts {
            0, 2 * 1000 * 1000
        };
        nanosleep(&ts, nullptr);
    }
}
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

double PointerTracker::calibrateScale(PortalInput *portal, double *residual)
{
    if (residual) {
        *residual = 0.0;
    }
    if (!m_dpy || !portal || !portal->isActive()) {
        return 0.0;
    }
    // 两个已知逻辑点，读 X 侧落点反推 scale（探测文档 §4.4-3 的做法）。
    const QPointF probes[2] = {QPointF(200.0, 200.0), QPointF(900.0, 700.0)};
    QPointF landed[2];
    for (int i = 0; i < 2; ++i) {
        if (!portal->moveTo(probes[i].x(), probes[i].y())) {
            return 0.0;
        }
        pump(m_dpy, 90);
        landed[i] = queryPointer();
        if (landed[i].x() < 0) {
            return 0.0;
        }
    }
    const QPointF deltaPhysical = landed[1] - landed[0];
    const QPointF deltaLogical = probes[1] - probes[0];
    if (qAbs(deltaLogical.x()) < 1.0 || qAbs(deltaLogical.y()) < 1.0) {
        return 0.0;
    }
    const double scaleX = deltaPhysical.x() / deltaLogical.x();
    const double scaleY = deltaPhysical.y() / deltaLogical.y();
    if (scaleX < 0.25 || scaleX > 4.0 || scaleY < 0.25 || scaleY > 4.0) {
        return 0.0;
    }
    if (qAbs(scaleX - scaleY) > 0.02 * qMax(scaleX, scaleY)) {
        return 0.0; // 两轴不一致说明读数不可信
    }
    const double scale = (scaleX + scaleY) * 0.5;
    if (residual) {
        // 以第二点为基准的残差（像素）。
        const QPointF predicted = landed[0] + QPointF(deltaLogical.x() * scale,
                                                      deltaLogical.y() * scale);
        *residual = QLineF(predicted, landed[1]).length();
    }
    return scale;
}
