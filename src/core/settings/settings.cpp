#include "settings.h"

#include "profile_matcher.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStringList>

#include <initializer_list>

namespace ws::settings {
namespace {

const QString kNormal = QStringLiteral("Normal");
const QString kFit = QStringLiteral("Fit");
const QString kFill = QStringLiteral("Fill");
const QString kAbsolute = QStringLiteral("Absolute");

QString canonicalScalingType(const QString& text)
{
    const QString lower = text.trimmed().toLower();
    if (lower == QLatin1String("normal") || lower == QLatin1String("factor")) {
        return kNormal;
    }
    if (lower == QLatin1String("fit")) {
        return kFit;
    }
    if (lower == QLatin1String("fill")) {
        return kFill;
    }
    if (lower == QLatin1String("absolute")) {
        return kAbsolute;
    }
    return kFit;
}

QJsonObject paramsToJson(const QHash<QString, double>& params)
{
    QJsonObject object;
    for (auto it = params.constBegin(); it != params.constEnd(); ++it) {
        object.insert(it.key(), it.value());
    }
    return object;
}

QHash<QString, double> paramsFromJson(const QJsonObject& object)
{
    QHash<QString, double> params;
    for (auto it = object.constBegin(); it != object.constEnd(); ++it) {
        if (it.value().isDouble()) {
            params.insert(it.key(), it.value().toDouble());
        }
    }
    return params;
}

QJsonObject effectToJson(const EffectEntry& entry)
{
    QJsonObject object;
    object.insert(QStringLiteral("effect"), entry.effect);
    object.insert(QStringLiteral("params"), paramsToJson(entry.params));
    object.insert(QStringLiteral("scalingType"), entry.scalingType);
    QJsonObject scale;
    scale.insert(QStringLiteral("x"), entry.scale.width());
    scale.insert(QStringLiteral("y"), entry.scale.height());
    object.insert(QStringLiteral("scale"), scale);
    return object;
}

EffectEntry effectFromJson(const QJsonObject& object)
{
    EffectEntry entry;
    entry.effect = object.value(QStringLiteral("effect")).toString().trimmed();
    entry.params = paramsFromJson(object.value(QStringLiteral("params")).toObject());
    entry.scalingType = canonicalScalingType(object.value(QStringLiteral("scalingType")).toString());
    const QJsonObject scale = object.value(QStringLiteral("scale")).toObject();
    entry.scale = QSizeF(scale.value(QStringLiteral("x")).toDouble(1.0),
                         scale.value(QStringLiteral("y")).toDouble(1.0));
    return entry;
}

QJsonArray effectsToJson(const QVector<EffectEntry>& effects)
{
    QJsonArray array;
    for (const EffectEntry& entry : effects) {
        array.append(effectToJson(entry));
    }
    return array;
}

QVector<EffectEntry> effectsFromJson(const QJsonValue& value)
{
    QVector<EffectEntry> effects;
    if (!value.isArray()) {
        return effects;
    }
    for (const QJsonValue& item : value.toArray()) {
        if (!item.isObject()) {
            continue;
        }
        EffectEntry entry = effectFromJson(item.toObject());
        if (!entry.effect.isEmpty()) {
            effects.append(entry);
        }
    }
    return effects;
}

QJsonObject croppingToJson(const Cropping& cropping)
{
    QJsonObject object;
    object.insert(QStringLiteral("left"), cropping.left);
    object.insert(QStringLiteral("top"), cropping.top);
    object.insert(QStringLiteral("right"), cropping.right);
    object.insert(QStringLiteral("bottom"), cropping.bottom);
    return object;
}

Cropping croppingFromJson(const QJsonObject& object)
{
    Cropping cropping;
    cropping.left = object.value(QStringLiteral("left")).toInt(0);
    cropping.top = object.value(QStringLiteral("top")).toInt(0);
    cropping.right = object.value(QStringLiteral("right")).toInt(0);
    cropping.bottom = object.value(QStringLiteral("bottom")).toInt(0);
    return cropping;
}

QJsonObject profileToJson(const Profile& profile)
{
    QJsonObject object;
    object.insert(QStringLiteral("name"), profile.name);
    object.insert(QStringLiteral("classNameRule"), profile.classNameRule);
    object.insert(QStringLiteral("pathRule"), profile.pathRule);
    object.insert(QStringLiteral("scalingMode"), profile.scalingMode);
    object.insert(QStringLiteral("autoScale"), profile.autoScale);
    object.insert(QStringLiteral("initialWindowedScale"), profile.initialWindowedScale);
    object.insert(QStringLiteral("customWindowedScale"), profile.customWindowedScale);
    object.insert(QStringLiteral("croppingEnabled"), profile.croppingEnabled);
    object.insert(QStringLiteral("cropping"), croppingToJson(profile.cropping));
    object.insert(QStringLiteral("outputAlignment"), profile.outputAlignment);
    object.insert(QStringLiteral("frameRateLimitEnabled"), profile.frameRateLimitEnabled);
    object.insert(QStringLiteral("maxFrameRate"), profile.maxFrameRate);
    return object;
}

Profile profileFromJson(const QJsonObject& object)
{
    Profile profile;
    const QString name = object.value(QStringLiteral("name")).toString().trimmed();
    if (!name.isEmpty()) {
        profile.name = name;
    }
    profile.classNameRule = object.value(QStringLiteral("classNameRule")).toString();
    profile.pathRule = object.value(QStringLiteral("pathRule")).toString();
    const QString mode = object.value(QStringLiteral("scalingMode")).toString().trimmed();
    if (!mode.isEmpty()) {
        profile.scalingMode = mode;
    }
    const QString autoScale = object.value(QStringLiteral("autoScale")).toString().trimmed();
    if (autoScale == QLatin1String("fullscreen") || autoScale == QLatin1String("windowed")
        || autoScale == QLatin1String("disabled")) {
        profile.autoScale = autoScale;
    }
    const QString initial = object.value(QStringLiteral("initialWindowedScale")).toString().trimmed();
    if (!initial.isEmpty()) {
        profile.initialWindowedScale = initial;
    }
    profile.customWindowedScale =
        object.value(QStringLiteral("customWindowedScale")).toDouble(1.25);
    profile.croppingEnabled = object.value(QStringLiteral("croppingEnabled")).toBool(false);
    profile.cropping = croppingFromJson(object.value(QStringLiteral("cropping")).toObject());
    const QString alignment = object.value(QStringLiteral("outputAlignment")).toString().trimmed();
    if (!alignment.isEmpty()) {
        profile.outputAlignment = alignment;
    }
    profile.frameRateLimitEnabled =
        object.value(QStringLiteral("frameRateLimitEnabled")).toBool(false);
    profile.maxFrameRate = object.value(QStringLiteral("maxFrameRate")).toInt(60);
    return profile;
}

QJsonObject shortcutsToJson(const Shortcuts& shortcuts)
{
    QJsonObject object;
    object.insert(QStringLiteral("scaleFullscreen"), shortcuts.scaleFullscreen);
    object.insert(QStringLiteral("scaleWindowed"), shortcuts.scaleWindowed);
    object.insert(QStringLiteral("toggleToolbar"), shortcuts.toggleToolbar);
    object.insert(QStringLiteral("screenshot"), shortcuts.screenshot);
    return object;
}

//! 迁移备份路径：config.json.bak-v1；已存在则加时间戳后缀（仍有冲突再加序号）。
QString backupFilePath(const QString& path)
{
    const QString base = path + QStringLiteral(".bak-v1");
    if (!QFileInfo::exists(base)) {
        return base;
    }
    const QString stamp =
        QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    QString candidate = QStringLiteral("%1-%2").arg(base, stamp);
    for (int i = 2; QFileInfo::exists(candidate); ++i) {
        candidate = QStringLiteral("%1-%2-%3").arg(base, stamp).arg(i);
    }
    return candidate;
}

Shortcuts shortcutsFromJson(const QJsonObject& object)
{
    Shortcuts shortcuts;
    const auto read = [&object](const char* key, QString* target) {
        const QString value = object.value(QLatin1String(key)).toString();
        if (!value.trimmed().isEmpty()) {
            *target = value.trimmed();
        }
    };
    read("scaleFullscreen", &shortcuts.scaleFullscreen);
    read("scaleWindowed", &shortcuts.scaleWindowed);
    read("toggleToolbar", &shortcuts.toggleToolbar);
    read("screenshot", &shortcuts.screenshot);
    return shortcuts;
}

} // namespace

QString configDirectory()
{
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.config");
    }
    return QDir(base).absoluteFilePath(QStringLiteral("windowScaling"));
}

QString settingsFilePath()
{
    return QDir(configDirectory()).absoluteFilePath(QStringLiteral("config.json"));
}

QVector<ScalingMode> builtinScalingModes()
{
    const auto preset = [](const QString& name, const QString& description,
                           std::initializer_list<const char*> effects) {
        ScalingMode mode;
        mode.name = name;
        mode.description = description;
        mode.effects.reserve(int(effects.size()));
        for (const char* effect : effects) {
            EffectEntry entry; // scalingType 缺省 Fit：固定尺寸效果该字段无效，插值效果按 Fit 铺满。
            entry.effect = QString::fromLatin1(effect);
            mode.effects.append(entry);
        }
        return mode;
    };

    QVector<ScalingMode> modes;
    modes.reserve(12);
    // 第 0 条保留原有「默认（Bilinear）」，不删。
    modes.append(preset(QStringLiteral("默认"), QString(), {"Bilinear"}));
    modes.append(preset(QStringLiteral("燃烧我的5090！！！"),
                        QStringLiteral("4K 屏玩 720p 及以下游戏；CuNNy-8x32 连跑两遍，显存与耗时都极高"),
                        {"CuNNy2/CuNNy-8x32-NVL", "CuNNy2/CuNNy-8x32-NVL",
                         "Anime4K/Anime4K_Restore_UL", "Lanczos"}));
    modes.append(preset(QStringLiteral("至尊"),
                        QStringLiteral("仅 4K 屏玩 720p 或以下的游戏；算法过度会使画面模糊"),
                        {"CuNNy2/CuNNy-4x24-NVL", "Lanczos", "Anime4K/Anime4K_Restore_UL",
                         "CuNNy2/CuNNy-4x24-NVL"}));
    modes.append(preset(QStringLiteral("终极"),
                        QStringLiteral("仅 4K 屏玩 720p 或以下的游戏；算法过度会使画面模糊"),
                        {"CuNNy2/CuNNy-4x16-NVL", "Lanczos", "Anime4K/Anime4K_Restore_L",
                         "CuNNy2/CuNNy-4x16-NVL"}));
    modes.append(preset(QStringLiteral("超级"),
                        QStringLiteral("仅 4K 屏玩 720p 或以下的游戏；算法过度会使画面模糊"),
                        {"CuNNy2/CuNNy-3x12-NVL", "Lanczos", "Anime4K/Anime4K_Restore_L",
                         "CuNNy2/CuNNy-3x12-NVL"}));
    modes.append(preset(QStringLiteral("最高"),
                        QStringLiteral("2K 及以下屏幕，或 4K 屏玩 1080p 游戏"),
                        {"CuNNy2/CuNNy-8x32-NVL", "Anime4K/Anime4K_Restore_UL", "Lanczos"}));
    modes.append(preset(QStringLiteral("超高"), QStringLiteral("2K 及以下屏幕"),
                        {"CuNNy2/CuNNy-4x16-NVL", "Lanczos", "Anime4K/Anime4K_Restore_VL"}));
    modes.append(preset(QStringLiteral("较高"), QStringLiteral("2K 及以下屏幕"),
                        {"CuNNy2/CuNNy-3x12-NVL", "Lanczos", "Anime4K/Anime4K_Restore_L"}));
    modes.append(preset(QStringLiteral("高"), QStringLiteral("2K 及以下屏幕"),
                        {"CuNNy2/CuNNy-fast-NVL", "Bicubic", "Anime4K/Anime4K_Restore_Soft_M"}));
    modes.append(preset(QStringLiteral("组合"), QStringLiteral("2K 及以下屏幕"),
                        {"CuNNy2/CuNNy-faster-NVL", "Bicubic",
                         "Anime4K/Anime4K_Restore_Soft_S"}));
    modes.append(preset(QStringLiteral("轻量化"), QStringLiteral("低配/集显"),
                        {"Bicubic", "Anime4K/Anime4K_Restore_Soft_S"}));
    modes.append(preset(QStringLiteral("超轻量化"), QStringLiteral("低配/集显"),
                        {"CuNNy2/CuNNy-faster-NVL", "Bicubic"}));
    return modes;
}

void applyBuiltinScalingModes(AppSettings* settings)
{
    if (!settings) {
        return;
    }
    settings->scalingModes = builtinScalingModes();
    settings->presetVersion = kPresetVersion;
}

AppSettings defaultSettings()
{
    AppSettings settings;

    EffectEntry bilinear;
    bilinear.effect = QStringLiteral("Bilinear");
    settings.chain = {bilinear};
    settings.scalingModes = builtinScalingModes();

    Profile profile;
    profile.name = QStringLiteral("默认");
    profile.classNameRule.clear();
    profile.pathRule.clear();
    profile.scalingMode = QStringLiteral("默认");
    settings.profiles = {profile};

    return settings;
}

QJsonObject settingsToJson(const AppSettings& settings)
{
    QJsonObject root;
    root.insert(QStringLiteral("version"), settings.version);
    root.insert(QStringLiteral("presetVersion"), settings.presetVersion);
    root.insert(QStringLiteral("language"), settings.language);
    root.insert(QStringLiteral("theme"), settings.theme);
    root.insert(QStringLiteral("showTray"), settings.showTray);
    root.insert(QStringLiteral("countdownSeconds"), settings.countdownSeconds);
    root.insert(QStringLiteral("shortcuts"), shortcutsToJson(settings.shortcuts));
    root.insert(QStringLiteral("minFrameRate"), settings.minFrameRate);
    root.insert(QStringLiteral("keepScreenOn"), settings.keepScreenOn);
    root.insert(QStringLiteral("allowScaleMaximized"), settings.allowScaleMaximized);
    root.insert(QStringLiteral("inlineEffectParams"), settings.inlineEffectParams);
    root.insert(QStringLiteral("touchEnabled"), settings.touchEnabled);
    root.insert(QStringLiteral("inputBackend"), settings.inputBackend);
    root.insert(QStringLiteral("portalRestoreToken"), settings.portalRestoreToken);
    root.insert(QStringLiteral("screenshotDirectory"), settings.screenshotDirectory);
    root.insert(QStringLiteral("screenshotTemplate"), settings.screenshotTemplate);
    root.insert(QStringLiteral("chain"), effectsToJson(settings.chain));

    QJsonArray modes;
    for (const ScalingMode& mode : settings.scalingModes) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), mode.name);
        object.insert(QStringLiteral("description"), mode.description);
        object.insert(QStringLiteral("effects"), effectsToJson(mode.effects));
        modes.append(object);
    }
    root.insert(QStringLiteral("scalingModes"), modes);

    QJsonArray profiles;
    for (const Profile& profile : settings.profiles) {
        profiles.append(profileToJson(profile));
    }
    root.insert(QStringLiteral("profiles"), profiles);
    return root;
}

bool settingsFromJson(const QJsonObject& root, AppSettings* out, QString* error)
{
    if (!root.contains(QStringLiteral("version"))) {
        if (error) {
            *error = QStringLiteral("缺少 version 字段");
        }
        return false;
    }

    AppSettings settings = defaultSettings();
    settings.version = root.value(QStringLiteral("version")).toInt(1);
    // 缺省 0（旧配置没有该字段）-> 触发一次预设迁移。
    settings.presetVersion = root.value(QStringLiteral("presetVersion")).toInt(0);

    const auto readText = [&root](const char* key, QString* target) {
        const QString value = root.value(QLatin1String(key)).toString().trimmed();
        if (!value.isEmpty()) {
            *target = value;
        }
    };
    readText("language", &settings.language);
    const QString theme = root.value(QStringLiteral("theme")).toString().trimmed().toLower();
    if (theme == QLatin1String("system") || theme == QLatin1String("light")
        || theme == QLatin1String("dark")) {
        settings.theme = theme;
    }
    settings.showTray = root.value(QStringLiteral("showTray")).toBool(settings.showTray);
    settings.countdownSeconds = qBound(1, root.value(QStringLiteral("countdownSeconds"))
                                              .toInt(settings.countdownSeconds), 5);
    settings.shortcuts = shortcutsFromJson(root.value(QStringLiteral("shortcuts")).toObject());
    settings.minFrameRate = root.value(QStringLiteral("minFrameRate")).toInt(settings.minFrameRate);
    settings.keepScreenOn = root.value(QStringLiteral("keepScreenOn")).toBool(false);
    settings.allowScaleMaximized =
        root.value(QStringLiteral("allowScaleMaximized")).toBool(false);
    settings.inlineEffectParams = root.value(QStringLiteral("inlineEffectParams")).toBool(false);
    settings.touchEnabled = root.value(QStringLiteral("touchEnabled")).toBool(false);
    {
        QString backend = root.value(QStringLiteral("inputBackend")).toString().trimmed().toLower();
        if (backend != QLatin1String("portal") && backend != QLatin1String("synthetic")) {
            backend = QStringLiteral("auto");
        }
        settings.inputBackend = backend;
    }
    settings.portalRestoreToken = root.value(QStringLiteral("portalRestoreToken")).toString();
    readText("screenshotDirectory", &settings.screenshotDirectory);
    readText("screenshotTemplate", &settings.screenshotTemplate);

    const QVector<EffectEntry> chain = effectsFromJson(root.value(QStringLiteral("chain")));
    if (!chain.isEmpty()) {
        settings.chain = chain;
    }

    const QJsonValue modesValue = root.value(QStringLiteral("scalingModes"));
    if (!modesValue.isArray()) {
        if (error) {
            *error = QStringLiteral("scalingModes 必须是数组");
        }
        return false;
    }
    QVector<ScalingMode> modes;
    for (const QJsonValue& item : modesValue.toArray()) {
        if (!item.isObject()) {
            continue;
        }
        const QJsonObject object = item.toObject();
        ScalingMode mode;
        mode.name = object.value(QStringLiteral("name")).toString().trimmed();
        if (mode.name.isEmpty()) {
            continue;
        }
        mode.description = object.value(QStringLiteral("description")).toString().trimmed();
        mode.effects = effectsFromJson(object.value(QStringLiteral("effects")));
        modes.append(mode);
    }
    if (modes.isEmpty()) {
        if (error) {
            *error = QStringLiteral("scalingModes 为空");
        }
        return false;
    }
    settings.scalingModes = modes;

    const QJsonValue profilesValue = root.value(QStringLiteral("profiles"));
    if (!profilesValue.isArray()) {
        if (error) {
            *error = QStringLiteral("profiles 必须是数组");
        }
        return false;
    }
    QVector<Profile> profiles;
    for (const QJsonValue& item : profilesValue.toArray()) {
        if (item.isObject()) {
            profiles.append(profileFromJson(item.toObject()));
        }
    }
    if (profiles.isEmpty()) {
        if (error) {
            *error = QStringLiteral("profiles 为空");
        }
        return false;
    }
    settings.profiles = profiles;

    *out = settings;
    return true;
}

bool loadSettings(AppSettings* out, QString* error, LoadReport* report)
{
    const QString path = settingsFilePath();
    const AppSettings defaults = defaultSettings();

    QFile file(path);
    if (!file.exists()) {
        *out = defaults;
        QString writeError;
        if (!saveSettings(defaults, &writeError) && error) {
            *error = QStringLiteral("已使用默认配置，但无法写入 %1：%2").arg(path, writeError);
        }
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        *out = defaults;
        if (error) {
            *error = QStringLiteral("无法读取 %1").arg(path);
        }
        return false;
    }
    const QByteArray data = file.readAll();
    file.close();

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        *out = defaults;
        if (error) {
            *error = QStringLiteral("%1 解析失败：%2（已退回默认配置，原文件未改动）")
                         .arg(path, parseError.errorString());
        }
        return false;
    }

    QString parseMessage;
    if (!settingsFromJson(document.object(), out, &parseMessage)) {
        *out = defaults;
        if (error) {
            *error = QStringLiteral("%1 无效：%2（已退回默认配置，原文件未改动）")
                         .arg(path, parseMessage);
        }
        return false;
    }

    // 「覆盖预设」语义：旧配置（presetVersion < kPresetVersion）先备份原文件，
    // 再用内置社区预设整表替换缩放模式；其它设置保持不变。
    if (out->presetVersion >= kPresetVersion) {
        return true;
    }
    const QString backup = backupFilePath(path);
    if (!QFile::copy(path, backup)) {
        // 备份失败时绝不覆盖用户配置：保留已解析结果，下次启动再试。
        if (error) {
            *error = QStringLiteral("%1 的预设版本为 %2（需要 %3），但备份到 %4 失败，"
                                    "缩放模式未改动")
                         .arg(path)
                         .arg(out->presetVersion)
                         .arg(kPresetVersion)
                         .arg(backup);
        }
        return true;
    }
    const int previousVersion = out->presetVersion;
    applyBuiltinScalingModes(out);
    QString saveError;
    if (!saveSettings(*out, &saveError) && error) {
        *error = QStringLiteral("已用内置预设替换缩放模式（原文件备份为 %1），但写回失败：%2")
                     .arg(backup, saveError);
    }
    if (report) {
        report->backupPath = backup;
        report->modeNames = scalingModeNames(*out);
        report->previousVersion = previousVersion;
    }
    return true;
}

bool saveSettings(const AppSettings& settings, QString* error)
{
    const QString path = settingsFilePath();
    if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
        if (error) {
            *error = QStringLiteral("无法创建目录 %1").arg(QFileInfo(path).absolutePath());
        }
        return false;
    }

    const QJsonDocument document(settingsToJson(settings));
    // QSaveFile 即「临时文件 + rename」：写入失败时原文件保持不变。
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("无法写入 %1").arg(path);
        }
        return false;
    }
    file.write(document.toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) {
            *error = QStringLiteral("写入 %1 失败：%2").arg(path, file.errorString());
        }
        return false;
    }
    return true;
}

bool storePortalRestoreToken(const QString& token, QString* error)
{
    if (token.isEmpty()) {
        return true;
    }
    const QString path = settingsFilePath();
    QJsonObject root;
    QFile file(path);
    if (file.exists() && file.open(QIODevice::ReadOnly)) {
        const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
        if (document.isObject()) {
            root = document.object();
        }
        file.close();
    }
    if (!root.contains(QStringLiteral("version")) && !root.isEmpty()) {
        // 不是本模块的 schema（例如 legacy 配置）：不覆盖，改用旁路文件保存 token。
        const QString sidePath =
            QDir(configDirectory()).absoluteFilePath(QStringLiteral("portal-token.json"));
        QJsonObject side;
        side.insert(QStringLiteral("portalRestoreToken"), token);
        QSaveFile sideFile(sidePath);
        if (!sideFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            if (error) {
                *error = QStringLiteral("无法写入 %1").arg(sidePath);
            }
            return false;
        }
        sideFile.write(QJsonDocument(side).toJson(QJsonDocument::Indented));
        return sideFile.commit();
    }
    root.insert(QStringLiteral("portalRestoreToken"), token);
    QSaveFile out(path);
    if (!QDir().mkpath(QFileInfo(path).absolutePath())
        || !out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("无法写入 %1").arg(path);
        }
        return false;
    }
    out.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!out.commit()) {
        if (error) {
            *error = QStringLiteral("写入 %1 失败：%2").arg(path, out.errorString());
        }
        return false;
    }
    return true;
}

const Profile& profileFor(const AppSettings& settings, const QString& winClass,
                          const QString& processName)
{
    static const Profile fallback = Profile();
    if (settings.profiles.isEmpty()) {
        return fallback;
    }
    for (int i = 1; i < settings.profiles.size(); ++i) {
        const Profile& profile = settings.profiles.at(i);
        if (profile.classNameRule.isEmpty() && profile.pathRule.isEmpty()) {
            continue; // 无规则 = 通配档，不抢默认档
        }
        if (wildcardMatch(profile.classNameRule, winClass)
            && wildcardMatch(profile.pathRule, processName)) {
            return profile;
        }
    }
    return settings.profiles.at(0);
}

const ScalingMode* scalingModeFor(const AppSettings& settings, const QString& name)
{
    for (const ScalingMode& mode : settings.scalingModes) {
        if (mode.name == name) {
            return &mode;
        }
    }
    return settings.scalingModes.isEmpty() ? nullptr : &settings.scalingModes.at(0);
}

QStringList scalingModeNames(const AppSettings& settings)
{
    QStringList names;
    for (const ScalingMode& mode : settings.scalingModes) {
        names.append(mode.name);
    }
    return names;
}

} // namespace ws::settings
