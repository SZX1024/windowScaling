#pragma once

#include <QPalette>
#include <QString>

class QApplication;

namespace ws::ui {

//! 启动后立刻调用一次：把系统调色板存档，"跟随系统" 用它还原。
void captureSystemPalette();

//! 选一个带 CJK 字形的界面字体（Qt 默认拉丁字体对中文回退太宽）。
void installAppFont();

QPalette darkPalette();

//! system | light | dark
void applyTheme(QApplication* app, const QString& theme);

} // namespace ws::ui
