#pragma once

//! 顶部工具栏三态（GAP-009，对齐 Magpie 语义）。
//! Off 不画；Always 常驻；AutoHide 鼠标靠近屏幕顶部显示、离开 2 秒隐藏。
//! 单独成文件是为了让 HostSession 的 Setup 不必包含整个 render_view.h。
enum class ToolbarState {
    Off,
    Always,
    AutoHide,
};

inline const char* toolbarStateName(ToolbarState state)
{
    switch (state) {
    case ToolbarState::Off:
        return "Off";
    case ToolbarState::Always:
        return "Always";
    case ToolbarState::AutoHide:
        return "AutoHide";
    }
    return "AutoHide";
}
