#pragma once

#include <QImage>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>
#include <QString>

class QPainter;

namespace ws {

//! 自绘光标配置（对应 Magpie 的「光标」一组设置）。
struct CursorConfig {
    bool enabled = false;
    double scaling = 0.0; //!< 0.0 = 跟随窗口缩放倍率，否则显式指定倍率 [0.25, 4.0]
    QString interpolationMode = QStringLiteral("nearest"); //!< "nearest" | "bilinear"
    bool adjustSpeed = true;
    bool autoHide = false;
    double autoHideDelaySec = 3.0; //!< [0.5, 30.0]
};

//! 自绘光标覆盖层：通过运行时探测 libXfixes.so.3 采集系统光标位图并按序列号缓存，
//! 若 XFixes 不可用则回退为内置锐利箭头位图。
class CursorOverlay {
public:
    CursorOverlay();
    ~CursorOverlay();

    CursorOverlay(const CursorOverlay&) = delete;
    CursorOverlay& operator=(const CursorOverlay&) = delete;

    void setConfig(const CursorConfig& config);
    const CursorConfig& config() const { return m_config; }

    //! 从 X11/XFixes 刷新当前系统光标图像（xDisplay 为 nullptr 时惰性自建只读连接）。
    bool refreshFromX11(void* xDisplay = nullptr);

    //! 当前已缓存的光标位图与热点（若尚未采集到则提供内置箭头位图）。
    QImage image() const;
    QPoint hotspot() const;

    //! 测试或离线回退用的内置 24x24 锐利箭头位图。
    static QImage fallbackArrowImage();

    double effectiveScale(const QSize& srcSize, const QRect& destRect) const;
    QPointF adjustedPosition(const QPointF& prevPos, const QPointF& rawPos, const QSize& srcSize,
                             const QRect& destRect) const;

    void paint(QPainter& painter, const QPoint& pos, const QSize& srcSize, const QRect& destRect);

private:
    CursorConfig m_config;
    void* m_ownedDisplay = nullptr;
    unsigned long m_lastSerial = 0;
    QImage m_cursorImage;
    QPoint m_hotspot = QPoint(1, 1);
};

} // namespace ws
