#pragma once

//! 缩放窗的 X Shape 输入区域（XShapeCombineRectangles(ShapeInput)）。
//!
//! 设计要点（docs/INPUT-CHANNEL-PROBE.md §7）：
//!  - 游戏模式：输入区域置空 -> 物理事件直接落到下面的游戏窗口（这是「真实事件」的关键）；
//!  - 工具栏模式：输入区域 = 工具栏矩形 -> 物理点击落在我们自己的工具栏上。
//!
//! 只在 portal 后端启用；synthetic 后端仍需要覆盖层收鼠标事件，绝不改它的 shape。
//! 独立 X 连接（与 Qt / Injector / PointerTracker 互不干扰）。

#include <QRect>
#include <QString>

struct _XDisplay;

class OverlayShape {
public:
    ~OverlayShape();

    bool open(QString *error);
    void close();
    bool isOpen() const { return m_dpy != nullptr; }

    //! rect 为空 -> 输入穿透（物理事件落到下层窗口）。
    void setInputRegion(unsigned long winId, const QRect &rect);
    //! 把输入区域恢复成「无 shape」（等价于从未设置过）。
    void restore(unsigned long winId);

private:
    _XDisplay *m_dpy = nullptr;
};
