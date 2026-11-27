#pragma once

#include <QString>

namespace ws::ui {

//! "zh-hans" | "en"；其它值按 zh-hans 处理。
void setLanguage(const QString& language);
QString language();

//! 取界面文案（缺键时返回 key 本身，便于发现漏词）。
QString text(const char* key);

} // namespace ws::ui
