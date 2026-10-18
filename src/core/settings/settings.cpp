#include "settings.h"

#include "profile_matcher.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QSaveFile>
#include <QStringList>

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

AppSettings defaultSettings()
{
    AppSettings settings;

    EffectEntry bilinear;
    bilinear.effect = QStringLiteral("Bilinear");
    settings.chain = {bilinear};

    ScalingMode mode;
    mode.name = QStringLiteral("默认");
    mode.effects = {bilinear};
    settings.scalingModes = {mode};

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

bool loadSettings(AppSettings* out, QString* error)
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
