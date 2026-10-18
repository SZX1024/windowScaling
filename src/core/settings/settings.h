#pragma once

//! config.json —— 对齐 Magpie 语义的配置模型。
//! 路径：$XDG_CONFIG_HOME/windowScaling/config.json
//! 首次运行写默认值；坏 JSON 回落到默认值（不改动原文件）；写入用「临时文件 + rename」。

#include <QHash>
#include <QSizeF>
#include <QString>
#include <QStringList>
#include <QVector>

class QJsonObject;

namespace ws::settings {

//! 效果链的一个节点（对齐 Magpie ScalingMode::EffectItem）。
struct EffectEntry {
    QString effect;
    QHash<QString, double> params;
    //! Normal（= 倍数）| Fit | Fill | Absolute（= 绝对像素），与 magpiefx::ScalingType 同名。
    QString scalingType = QStringLiteral("Fit");
    QSizeF scale = QSizeF(1.0, 1.0);
};

//! 缩放模式：一组有序效果。
struct ScalingMode {
    QString name;
    QVector<EffectEntry> effects;
};

struct Cropping {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

//! 配置档。
struct Profile {
    QString name = QStringLiteral("默认");
    QString classNameRule; //!< WM_CLASS（支持 * 通配，大小写不敏感）
    QString pathRule;      //!< 进程可执行文件 basename
    QString scalingMode = QStringLiteral("默认");
    QString autoScale = QStringLiteral("disabled"); //!< disabled | fullscreen | windowed
    QString initialWindowedScale = QStringLiteral("auto"); //!< auto | 1.25 | 1.5 | 2 | custom
    double customWindowedScale = 1.25;
    QString outputAlignment = QStringLiteral("center");
    bool croppingEnabled = false;
    Cropping cropping;
    bool frameRateLimitEnabled = false;
    int maxFrameRate = 60;
};

struct Shortcuts {
    QString scaleFullscreen = QStringLiteral("Ctrl+Alt+M");
    QString scaleWindowed = QStringLiteral("Ctrl+Alt+W");
    QString toggleToolbar = QStringLiteral("Ctrl+Alt+D");
    QString screenshot = QStringLiteral("Ctrl+Alt+S");
};

//! config.json 的内存形态。
struct AppSettings {
    int version = 1;
    QString language = QStringLiteral("zh-hans");
    QString theme = QStringLiteral("system"); //!< system | light | dark
    bool showTray = true;
    int countdownSeconds = 3;
    Shortcuts shortcuts;
    int minFrameRate = 10;
    bool keepScreenOn = false;
    bool allowScaleMaximized = false;
    bool inlineEffectParams = false;
    //! GAP-007：触控屏单点映射（缺省关闭）。
    bool touchEnabled = false;
    //! 输入后端（真实事件层）：synthetic（缺省）| portal | auto（portal 优先、失败回退）。
    //! 默认 synthetic：portal 会弹系统授权框，必须由用户显式开启（--input=portal 或本字段）。
    QString inputBackend = QStringLiteral("synthetic");
    //! portal RemoteDesktop 的 restore_token（persist_mode=2 返回）；带上可争取免弹窗。
    QString portalRestoreToken;
    //! GAP-008：截图目录与文件名模板（空 = Screenshot 的缺省值）。
    QString screenshotDirectory;
    QString screenshotTemplate;
    QVector<EffectEntry> chain;
    QVector<ScalingMode> scalingModes;
    QVector<Profile> profiles;
};

//! $XDG_CONFIG_HOME/windowScaling（缺省 ~/.config/windowScaling）。
QString configDirectory();
QString settingsFilePath();

//! 首次运行写入的默认配置。
AppSettings defaultSettings();

QJsonObject settingsToJson(const AppSettings& settings);
bool settingsFromJson(const QJsonObject& root, AppSettings* out, QString* error);

//! 读取配置：文件不存在时写入默认值；解析失败时 out = 默认值并给出 error。
bool loadSettings(AppSettings* out, QString* error);

//! 原子写入（QSaveFile：临时文件 + rename）。
bool saveSettings(const AppSettings& settings, QString* error);

//! 只更新 portalRestoreToken 一个字段（外科手术式改写：保留文件里其它内容，
//! 避免为了一个 token 把 legacy 配置覆盖成新 schema）。
bool storePortalRestoreToken(const QString& token, QString* error);

//! 命中的配置档；未命中回落 profiles[0]（空列表时返回内置默认档）。
//! 规则：非默认档按顺序匹配（WM_CLASS 与进程名**两者都命中**）；两条规则都为空视为通配默认档，不参与匹配。
const Profile& profileFor(const AppSettings& settings, const QString& winClass,
                          const QString& processName);

const ScalingMode* scalingModeFor(const AppSettings& settings, const QString& name);

//! 链节点 -> host 层的 ChainEntry 视图（含 GAP-001 的 scalingType/scale）。
QStringList scalingModeNames(const AppSettings& settings);

} // namespace ws::settings
