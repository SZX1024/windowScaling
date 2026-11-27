#pragma once

#include <QString>

namespace ws::ui {

//! --ui-smoke <目录>：切换 5 个页面并 grab() 存 PNG，然后直接返回（不进事件循环）。
int runUiSmoke(const QString& directory);

} // namespace ws::ui
