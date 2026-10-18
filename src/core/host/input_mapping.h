#pragma once

//! 输入层坐标换算（纯函数，无 X/Qt 依赖，可离线单测）。
//! 三个空间：
//!   控件内坐标（Widget local，Qt 逻辑像素）
//!   X 物理像素（Xwayland 根窗口坐标；游戏窗口几何、XQueryPointer 都在这套空间）
//!   EIS 逻辑像素（libei 绝对坐标；= X 物理 / 桌面缩放，本机 1.25）
//! 本文件只做换算，不做 I/O，因此 --input-selftest 可以离线验证映射。

#include <QMargins>
#include <QPoint>
#include <QPointF>
#include <QRect>
#include <QSize>

namespace ws::input {

//! 控件内坐标 -> 游戏窗口客户区坐标。
//! 与 RenderGLWidget::mapToGame 完全同源（后者直接转发到这里），
//! 包含 GAP-003 的裁剪偏移：gameLocal = 裁剪偏移 + 归一化 * 裁剪后尺寸。
inline QPoint gameLocalFromLocal(const QRect &dest, const QSize &src, const QMargins &crop,
                                 const QPoint &local)
{
    if (dest.isEmpty() || src.isEmpty()) {
        return QPoint(0, 0);
    }
    const double u = qBound(0.0, double(local.x() - dest.x()) / double(dest.width()), 1.0);
    const double v = qBound(0.0, double(local.y() - dest.y()) / double(dest.height()), 1.0);
    const int gx = qBound(0, int(u * (src.width() - 1) + 0.5), src.width() - 1);
    const int gy = qBound(0, int(v * (src.height() - 1) + 0.5), src.height() - 1);
    return QPoint(crop.left() + gx, crop.top() + gy);
}

//! 游戏窗口客户区坐标 -> 屏幕物理像素（物理指针要落到的位置）。
inline QPointF gameLocalToScreenPhysical(const QRect &gameRect, const QPoint &gameLocal)
{
    return QPointF(double(gameRect.x() + gameLocal.x()), double(gameRect.y() + gameLocal.y()));
}

//! X 物理像素 -> EIS 逻辑像素。
inline QPointF physicalToLogical(const QPointF &physical, double eisScale)
{
    const double scale = eisScale > 0.0 ? eisScale : 1.0;
    return QPointF(physical.x() / scale, physical.y() / scale);
}

//! EIS 逻辑像素 -> X 物理像素（标定/自检用）。
inline QPointF logicalToPhysical(const QPointF &logical, double eisScale)
{
    const double scale = eisScale > 0.0 ? eisScale : 1.0;
    return QPointF(logical.x() * scale, logical.y() * scale);
}

} // namespace ws::input
