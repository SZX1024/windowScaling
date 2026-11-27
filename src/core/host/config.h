#pragma once

#include "effect_desc.h"

#include <QHash>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

namespace ws {

//! 配置里的一条链节点：效果名 + 覆盖参数 + 配方层缩放（GAP-001，对齐 Magpie ScalingMode::EffectItem）。
struct ChainEntry {
    QString effect;
    QHash<QString, double> params;
    //! Normal（倍数）| Fit | Fill | Absolute（绝对像素），大小写不敏感。
    QString scalingType = QStringLiteral("Fit");
    QSizeF scale = QSizeF(1.0, 1.0);
};

//! 一个内置缩放模式（F2 循环）。
struct Mode {
    QString name;
    QVector<ChainEntry> chain;
};

//! ~/.config/windowScaling/config.json 的内存形态。
struct Config {
    QString path;
    QVector<ChainEntry> chain; //!< 顶层默认链（= 首个模式之外独立存在，供 --chain 覆盖）
    QVector<Mode> modes;
};

//! $XDG_CONFIG_HOME/windowScaling/config.json（缺省 ~/.config/...）。
QString configFilePath();

//! 首次运行写入的默认配置。
Config defaultConfig();

//! 读取配置；文件不存在时写入默认配置并返回它。解析失败时保留 defaults 并返回错误文本。
bool loadConfig(Config* out, QString* error);

bool saveConfig(const Config& config, QString* error);

//! --dump-config 输出（规范化 JSON 文本）。
QString configToJson(const Config& config);

//! 链节点 -> magpiefx 的 EffectOption（GAP-001：带每效果的 scalingType/scale；
//! 无法识别的类型回退 Fit 并写入 warnings）。链末仍由 Pipeline 自动补 Bicubic。
QVector<magpiefx::EffectOption> toEffectOptions(const QVector<ChainEntry>& chain,
                                               QStringList* warnings = nullptr);

//! 解析 --chain "Bilinear,CAS/CAS"。
bool parseChainList(const QString& text, QVector<ChainEntry>* out, QString* error);

//! 解析并应用 --set "CAS/CAS.sharpness=0.8" 到链上同名效果。
bool applyParameterSet(const QString& text, QVector<ChainEntry>* chain, QString* error);

QString chainToString(const QVector<ChainEntry>& chain);

} // namespace ws
