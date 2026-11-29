#include "cursor_overlay.h"

#include <QPainter>
#include <QRectF>

#include <X11/Xlib.h>
#include <dlfcn.h>

#ifdef Always
#undef Always
#endif

namespace ws {
namespace {

// 与 <X11/extensions/Xfixes.h> ABI 完全一致的 XFixesCursorImage 结构，避免编译期强依赖头文件。
struct WsXFixesCursorImage {
    short x;
    short y;
    unsigned short width;
    unsigned short height;
    unsigned short xhot;
    unsigned short yhot;
    unsigned long cursor_serial;
    unsigned long* pixels;
    unsigned long atom;
    const char* name;
};

using XFixesGetCursorImageFn = WsXFixesCursorImage* (*)(Display*);

XFixesGetCursorImageFn resolveXFixesGetCursorImage()
{
    static XFixesGetCursorImageFn fn = []() -> XFixesGetCursorImageFn {
        void* handle = nullptr;
        for (const char* name : {"libXfixes.so.3", "libXfixes.so"}) {
            handle = ::dlopen(name, RTLD_LAZY | RTLD_LOCAL);
            if (handle) {
                break;
            }
        }
        if (!handle) {
            return nullptr;
        }
        return reinterpret_cast<XFixesGetCursorImageFn>(
            ::dlsym(handle, "XFixesGetCursorImage"));
    }();
    return fn;
}

} // namespace

CursorOverlay::CursorOverlay() = default;

CursorOverlay::~CursorOverlay()
{
    if (m_ownedDisplay) {
        XCloseDisplay(static_cast<Display*>(m_ownedDisplay));
        m_ownedDisplay = nullptr;
    }
}

void CursorOverlay::setConfig(const CursorConfig& config)
{
    m_config = config;
    if (m_config.scaling > 0.0) {
        m_config.scaling = qBound(0.25, m_config.scaling, 4.0);
    }
    m_config.autoHideDelaySec = qBound(0.5, m_config.autoHideDelaySec, 30.0);
    if (m_config.interpolationMode.compare(QLatin1String("bilinear"), Qt::CaseInsensitive) == 0) {
        m_config.interpolationMode = QStringLiteral("bilinear");
    } else {
        m_config.interpolationMode = QStringLiteral("nearest");
    }
}

QImage CursorOverlay::fallbackArrowImage()
{
    static const QImage arrow = [] {
        // 24x24 经典白芯黑边箭头，hotspot 在 (1, 1)
        static const char* const kRows[24] = {
            "X.......................",
            "XX......................",
            "XWX.....................",
            "XWWX....................",
            "XWWWX...................",
            "XWWWWX..................",
            "XWWWWWX.................",
            "XWWWWWWX................",
            "XWWWWWWWX...............",
            "XWWWWWWWWX..............",
            "XWWWWWWWWWX.............",
            "XWWWWWWWWWWX............",
            "XWWWWWWWXXXXX...........",
            "XWWWWWX.................",
            "XWWWXXWX................",
            "XWWX.XWWX...............",
            "XWX...XWWX..............",
            "XX....XWWX..............",
            "X......XWWX.............",
            ".......XWWX.............",
            "........XXX.............",
            "........................",
            "........................",
            "........................",
        };
        QImage img(24, 24, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        for (int y = 0; y < 24; ++y) {
            auto* line = reinterpret_cast<QRgb*>(img.scanLine(y));
            for (int x = 0; x < 24; ++x) {
                const char ch = kRows[y][x];
                if (ch == 'X') {
                    line[x] = qRgba(12, 12, 14, 255);
                } else if (ch == 'W') {
                    line[x] = qRgba(255, 255, 255, 255);
                }
            }
        }
        return img;
    }();
    return arrow;
}

bool CursorOverlay::refreshFromX11(void* xDisplay)
{
    XFixesGetCursorImageFn getCursor = resolveXFixesGetCursorImage();
    if (!getCursor) {
        return false;
    }
    Display* dpy = static_cast<Display*>(xDisplay);
    if (!dpy) {
        if (!m_ownedDisplay) {
            m_ownedDisplay = XOpenDisplay(nullptr);
        }
        dpy = static_cast<Display*>(m_ownedDisplay);
    }
    if (!dpy) {
        return false;
    }
    WsXFixesCursorImage* img = getCursor(dpy);
    if (!img) {
        return false;
    }
    if (img->width > 0 && img->height > 0 && img->pixels) {
        if (img->cursor_serial != m_lastSerial || m_cursorImage.isNull()) {
            const int w = int(img->width);
            const int h = int(img->height);
            QImage captured(w, h, QImage::Format_ARGB32_Premultiplied);
            for (int y = 0; y < h; ++y) {
                auto* dst = reinterpret_cast<quint32*>(captured.scanLine(y));
                for (int x = 0; x < w; ++x) {
                    dst[x] = static_cast<quint32>(img->pixels[y * w + x] & 0xFFFFFFFFUL);
                }
            }
            m_cursorImage = captured;
            m_hotspot = QPoint(qBound(0, int(img->xhot), qMax(0, w - 1)),
                               qBound(0, int(img->yhot), qMax(0, h - 1)));
            m_lastSerial = img->cursor_serial;
        }
    }
    XFree(img);
    return !m_cursorImage.isNull();
}

QImage CursorOverlay::image() const
{
    return m_cursorImage.isNull() ? fallbackArrowImage() : m_cursorImage;
}

QPoint CursorOverlay::hotspot() const
{
    return m_cursorImage.isNull() ? QPoint(1, 1) : m_hotspot;
}

double CursorOverlay::effectiveScale(const QSize& srcSize, const QRect& destRect) const
{
    if (srcSize.isEmpty() || destRect.isEmpty()) {
        return 1.0;
    }
    const double base = m_config.scaling > 0.0
                            ? m_config.scaling
                            : (double(destRect.width()) / double(qMax(1, srcSize.width())));
    return qBound(0.25, base, 8.0);
}

QPointF CursorOverlay::adjustedPosition(const QPointF& prevPos, const QPointF& rawPos,
                                        const QSize& srcSize, const QRect& destRect) const
{
    if (!m_config.adjustSpeed || srcSize.isEmpty() || destRect.isEmpty()) {
        return rawPos;
    }
    const double scale = double(destRect.width()) / double(qMax(1, srcSize.width()));
    if (scale <= 1.0) {
        return rawPos;
    }
    return prevPos + (rawPos - prevPos) / scale;
}

void CursorOverlay::paint(QPainter& painter, const QPoint& pos, const QSize& srcSize,
                          const QRect& destRect)
{
    if (!m_config.enabled) {
        return;
    }
    const QImage img = image();
    if (img.isNull()) {
        return;
    }
    const double scale = effectiveScale(srcSize, destRect);
    const QPoint hot = hotspot();
    const bool bilinear =
        m_config.interpolationMode.compare(QLatin1String("bilinear"), Qt::CaseInsensitive) == 0;

    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, bilinear);
    const QRectF target(pos.x() - hot.x() * scale, pos.y() - hot.y() * scale,
                        img.width() * scale, img.height() * scale);
    painter.drawImage(target, img);
    painter.restore();
}

} // namespace ws
