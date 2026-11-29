#pragma once

//! 多显示器策略解析：closest（最近/最大相交）| intersected（全部相交屏合并）| all（全屏合并）。

#include <QRect>
#include <QString>
#include <QVector>

class QScreen;

namespace ws {

//! 纯计算接口（便于离线单测）：在给定屏幕矩形集合中按策略选出覆盖窗口几何。
QRect resolveOverlayGeometry(const QRect& targetRect, const QVector<QRect>& screenRects,
                             const QString& mode);

//! 运行时多显示器解析：targetRect 为 X11 设备像素坐标，返回 Qt 逻辑坐标几何（可直接用于 RenderView::setGeometry）。
QRect resolveOverlayGeometryForTarget(const QRect& targetRect, const QString& mode);

//! 查找与目标窗口（X11 设备像素坐标）最匹配的 QScreen（失败回退 primaryScreen）。
QScreen* screenForTarget(const QRect& targetRect);

//! 规范化多显示器策略名（closest | intersected | all），未知回退 "closest"。
QString canonicalMultiMonitorMode(const QString& mode);

} // namespace ws
