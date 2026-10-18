#include "overlay_shape.h"

#include <X11/Xlib.h>
#include <X11/extensions/shape.h>

OverlayShape::~OverlayShape()
{
    close();
}

bool OverlayShape::open(QString *error)
{
    if (m_dpy) {
        return true;
    }
    m_dpy = XOpenDisplay(nullptr);
    if (!m_dpy) {
        if (error) {
            *error = QStringLiteral("无法打开 X Display（Shape 输入区域需要独立 X 连接）");
        }
        return false;
    }
    int eventBase = 0;
    int errorBase = 0;
    if (!XShapeQueryExtension(m_dpy, &eventBase, &errorBase)) {
        if (error) {
            *error = QStringLiteral("X 服务器没有 SHAPE 扩展");
        }
        close();
        return false;
    }
    return true;
}

void OverlayShape::close()
{
    if (m_dpy) {
        XCloseDisplay(m_dpy);
        m_dpy = nullptr;
    }
}

void OverlayShape::setInputRegion(unsigned long winId, const QRect &rect)
{
    if (!m_dpy || winId == 0) {
        return;
    }
    if (rect.isEmpty()) {
        // 0 个矩形 = 空区域 = 输入完全穿透。注意不能用 None mask（那是「恢复成没设过」）。
        XShapeCombineRectangles(m_dpy, Window(winId), ShapeInput, 0, 0, nullptr, 0, ShapeSet,
                                Unsorted);
    } else {
        XRectangle rectangle;
        rectangle.x = short(rect.x());
        rectangle.y = short(rect.y());
        rectangle.width = ushort(rect.width());
        rectangle.height = ushort(rect.height());
        XShapeCombineRectangles(m_dpy, Window(winId), ShapeInput, 0, 0, &rectangle, 1, ShapeSet,
                                Unsorted);
    }
    XFlush(m_dpy);
}

void OverlayShape::restore(unsigned long winId)
{
    if (!m_dpy || winId == 0) {
        return;
    }
    XShapeCombineMask(m_dpy, Window(winId), ShapeInput, 0, 0, None, ShapeSet);
    XFlush(m_dpy);
}
