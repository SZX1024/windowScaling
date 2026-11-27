#pragma once

//! 配置档 -> 宿主 Setup 的公共换算（CLI 与界面两条路径共用，避免各写一份）。

#include "core/settings/settings.h"

#include <QMargins>

namespace ws {

//! GAP-002：initialWindowedScale -> 倍率数值。空/auto -> 0（= auto 计算）。
//! "custom" 取 customWindowedScale；其余按字面数值解析，夹到 [0.25, 8]。
inline double windowedScaleFromProfile(const settings::Profile& profile)
{
    const QString text = profile.initialWindowedScale.trimmed().toLower();
    if (text.isEmpty() || text == QLatin1String("auto")) {
        return 0.0;
    }
    if (text == QLatin1String("custom")) {
        return qBound(0.25, profile.customWindowedScale, 8.0);
    }
    bool ok = false;
    const double value = text.toDouble(&ok);
    if (!ok || value <= 0.0) {
        return 0.0;
    }
    return qBound(0.25, value, 8.0);
}

//! GAP-003：配置档裁剪 -> 捕获层裁剪边距（关闭时全 0）。
inline QMargins cropMarginsFromProfile(const settings::Profile& profile)
{
    if (!profile.croppingEnabled) {
        return QMargins();
    }
    return QMargins(qMax(0, profile.cropping.left), qMax(0, profile.cropping.top),
                    qMax(0, profile.cropping.right), qMax(0, profile.cropping.bottom));
}

} // namespace ws
