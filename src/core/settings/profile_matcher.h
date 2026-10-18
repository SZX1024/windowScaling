#pragma once

#include <QString>

namespace ws::settings {

//! 通配匹配：* 匹配任意长度，大小写不敏感。空 pattern 视为通配（匹配任何文本）。
bool wildcardMatch(const QString& pattern, const QString& text);

//! 一个窗口的匹配要素。
struct WindowIdentity {
    unsigned long id = 0;
    QString winClass;    //!< WM_CLASS 的 res_class
    QString processName; //!< _NET_WM_PID -> /proc/<pid>/exe 的 basename
    QString title;
};

//! /proc/<pid>/exe 的 basename（读不到时为空）。
QString processNameForPid(unsigned long pid);

//! 读 _NET_ACTIVE_WINDOW（缺失时返回 0）。
unsigned long activeWindowId();
//! 读 WM_CLASS / _NET_WM_PID（缺失时字段为空）。
WindowIdentity queryWindowIdentity(unsigned long windowId);
//! 当前前台窗口；前台窗口是子窗口时向上找带 WM_CLASS 的祖先。
WindowIdentity foregroundIdentity();

} // namespace ws::settings
