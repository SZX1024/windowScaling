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
#include <QString>
#include <QVector>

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

// ---- EIS 缩放标定（纯函数，--input-selftest 用假读数验证选优逻辑）-----------------------------

//! 一次「注入逻辑点 -> XQueryPointer 读回物理点」的读数。
struct ScaleSample {
    QPointF logical;  //!< 注入的 EIS 逻辑坐标
    QPointF physical; //!< 读回的 X 物理坐标
};

struct ScaleChoice {
    double scale = 0.0;    //!< 选中的缩放；0 = 所有候选都超出容差
    double residual = 0.0; //!< 选中候选的最大残差（物理像素）
    int candidates = 0;    //!< 参与比较的候选数量
};

//! 候选缩放集合：Qt devicePixelRatio、1.0、1.25、1.5、2.0、物理宽/逻辑宽。
//! 去重、只保留 (0.5, 4.0) 内的值；顺序 = 参数给定顺序（dpr 最优先，便于"意料之中"的选优）。
QVector<double> scaleCandidates(double devicePixelRatio, int physicalWidth, int logicalWidth);

//! 单个候选在全部读数上的最大残差（物理像素）：max|physical - logical*scale|。
double scaleResidual(const QVector<ScaleSample> &samples, double scale);

//! 逐个候选算 scaleResidual，取残差最小者；残差 > tolerance 判失败（scale=0）。
ScaleChoice selectScale(const QVector<double> &candidates, const QVector<ScaleSample> &samples,
                        double tolerance);

//! --input-trace 的一行（真机与自检共用同一实现，保证格式可测）。
//! 例：虚拟光标=(939,964) 模式=game gameLocal=(178,193) EIS目标(逻辑)=(751,771)
//!     实测指针=(938,963) 残差=(-1,-1)
QString formatPointerTrace(const QPointF &virtualPos, bool toolbarMode, const QPoint &gameLocal,
                           const QPointF &eisLogical, const QPointF &measured, double eisScale);

} // namespace ws::input
