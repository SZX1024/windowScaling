#pragma once

//! GAP-005 配置字符串 -> magpiefx::OutputAlignment。
//! 注意：magpiefx::outputAlignmentFromName() 先把输入 toLower()，却拿 "topLeft" 这类
//! camelCase 名字去比，因此 topLeft/topCenter/... 这六个多词名字永远匹配失败（只
//! "left"/"center"/"right" 能用）。magpiefx 已定稿不可改，这里在宿主层做归一化，
//! 同时接受 topLeft / top-left / top_left / topleft 与 TopLeft 等写法。

#include "pipeline.h"

#include <QString>

namespace ws {

inline bool outputAlignmentFromSetting(const QString& text, magpiefx::OutputAlignment* out)
{
    if (magpiefx::outputAlignmentFromName(text, out)) {
        return true;
    }
    static const char* kNames[9] = {"topLeft",     "topCenter", "topRight", "left",   "center",
                                   "right",       "bottomLeft", "bottomCenter", "bottomRight"};
    QString wanted = text.trimmed().toLower();
    wanted.remove(QLatin1Char('-'));
    wanted.remove(QLatin1Char('_'));
    wanted.remove(QLatin1Char(' '));
    if (wanted.isEmpty()) {
        return false;
    }
    for (int i = 0; i < 9; ++i) {
        QString candidate = QString::fromLatin1(kNames[i]).toLower();
        if (candidate == wanted) {
            if (out) {
                *out = static_cast<magpiefx::OutputAlignment>(i);
            }
            return true;
        }
    }
    return false;
}

} // namespace ws
