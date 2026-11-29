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
    //! 面向用户的适用场景说明（内置社区预设自带）；空 = 界面只显示名称。
    QString description;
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
    QString scaleMode = QStringLiteral("fit"); //!< fit | integer | stretch
    QString multiMonitorMode = QStringLiteral("closest"); //!< closest | intersected | all
    QString outputAlignment = QStringLiteral("center");
    bool is3DGameMode = false;
    bool captureTitleBar = false;
    QString duplicateFrameDetectionMode = QStringLiteral("dynamic"); //!< dynamic | always | never
    bool drawCursor = false;
    double cursorScaling = 0.0; //!< 0 = 跟随画面缩放比例
    QString cursorInterpolationMode = QStringLiteral("nearest"); //!< nearest | bilinear
    bool adjustCursorSpeed = true;
    bool autoHideCursor = false;
    double autoHideCursorDelay = 3.0;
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

//! 内置预设版本：配置里的 presetVersion 低于此值即触发一次迁移（备份 + 替换 scalingModes）。
constexpr int kPresetVersion = 2;

//! config.json 的内存形态。
struct AppSettings {
    int version = 1;
    //! 内置缩放模式预设的版本（旧配置缺省 0，加载时迁移到 kPresetVersion）。
    int presetVersion = kPresetVersion;
    QString language = QStringLiteral("zh-hans");
    QString theme = QStringLiteral("system"); //!< system | light | dark
    bool showTray = true;
    bool autoScaleEnabled = false;
    bool firstRunCompleted = false;
    bool launchAtStartup = false;
    int countdownSeconds = 3;
    Shortcuts shortcuts;
    int minFrameRate = 10;
    bool keepScreenOn = false;
    bool allowScaleMaximized = false;
    bool inlineEffectParams = false;
    //! GAP-007：触控屏单点映射（缺省关闭）。
    bool touchEnabled = false;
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

//! 内置缩放模式：第 0 条「默认」（Bilinear）+ 11 条社区预设（顺序与描述逐字照抄社区发布）。
//! 效果名用本仓的 effects/ 路径（CuNNy2/*、Anime4K/*、Lanczos、Bicubic）。
QVector<ScalingMode> builtinScalingModes();

//! 用内置预设整表替换 scalingModes，并把 presetVersion 写成 kPresetVersion。
//! 只动缩放模式，不动配置档等其它设置；写盘由调用方（saveSettings / settingsChanged）负责。
void applyBuiltinScalingModes(AppSettings* settings);

QJsonObject settingsToJson(const AppSettings& settings);
bool settingsFromJson(const QJsonObject& root, AppSettings* out, QString* error);

//! 加载时的预设迁移结果（供界面 / CLI 提示）。
struct LoadReport {
    //! 迁移时生成的备份文件（空 = 未发生迁移）。
    QString backupPath;
    //! 迁移后写入的模式名（空 = 未发生迁移）。
    QStringList modeNames;
    //! 迁移前的预设版本（0 = 旧配置没有 presetVersion 字段）。
    int previousVersion = 0;
};

//! 读取配置：文件不存在时写入默认值；解析失败时 out = 默认值并给出 error。
//! presetVersion < kPresetVersion 时迁移：先备份 config.json -> config.json.bak-v1
//! （同名已存在则加时间戳后缀），再用内置预设替换 scalingModes 并写回 presetVersion。
bool loadSettings(AppSettings* out, QString* error, LoadReport* report = nullptr);

//! 原子写入（QSaveFile：临时文件 + rename）。
bool saveSettings(const AppSettings& settings, QString* error);

//! 命中的配置档；未命中回落 profiles[0]（空列表时返回内置默认档）。
//! 规则：非默认档按顺序匹配（WM_CLASS 与进程名**两者都命中**）；两条规则都为空视为通配默认档，不参与匹配。
const Profile& profileFor(const AppSettings& settings, const QString& winClass,
                          const QString& processName);

const ScalingMode* scalingModeFor(const AppSettings& settings, const QString& name);

//! 链节点 -> host 层的 ChainEntry 视图（含 GAP-001 的 scalingType/scale）。
QStringList scalingModeNames(const AppSettings& settings);

QJsonObject exportScalingModesJson(const QVector<ScalingMode>& modes);
bool importScalingModesJson(const QByteArray& json, QVector<ScalingMode>* outModes,
                            QString* error = nullptr);
void mergeImportedScalingModes(AppSettings* settings, const QVector<ScalingMode>& imported,
                               bool overwriteExisting = true);

void setPortableModeFlag(bool forced);
QString portableRootDirectory();
bool isPortableMode();
bool setPortableMode(bool enabled, QString* error = nullptr);
QString logDirectory();
QString portableShaderCacheDirectory();

QString autostartFilePath();
bool isAutostartEnabled();
bool setAutostartEnabled(bool enabled, const QString& execPath = QString(),
                         QString* error = nullptr);

} // namespace ws::settings
