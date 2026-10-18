#include "config.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>

namespace ws {
namespace {

QJsonObject entryToJson(const ChainEntry& entry)
{
    QJsonObject object;
    object.insert(QStringLiteral("effect"), entry.effect);
    QJsonObject params;
    for (auto it = entry.params.constBegin(); it != entry.params.constEnd(); ++it) {
        params.insert(it.key(), it.value());
    }
    object.insert(QStringLiteral("params"), params);
    return object;
}

Mode modeFromJson(const QJsonObject& object, bool* ok);

bool chainFromJson(const QJsonValue& value, QVector<ChainEntry>* out, QString* error)
{
    if (!value.isArray()) {
        if (error) {
            *error = QStringLiteral("chain 必须是数组");
        }
        return false;
    }
    out->clear();
    for (const QJsonValue& item : value.toArray()) {
        ChainEntry entry;
        if (item.isString()) {
            entry.effect = item.toString().trimmed();
        } else if (item.isObject()) {
            const QJsonObject object = item.toObject();
            entry.effect = object.value(QStringLiteral("effect")).toString().trimmed();
            const QJsonObject params = object.value(QStringLiteral("params")).toObject();
            for (auto it = params.constBegin(); it != params.constEnd(); ++it) {
                entry.params.insert(it.key(), it.value().toDouble());
            }
        } else {
            if (error) {
                *error = QStringLiteral("chain 节点必须是字符串或对象");
            }
            return false;
        }
        if (entry.effect.isEmpty()) {
            if (error) {
                *error = QStringLiteral("chain 节点缺少 effect 字段");
            }
            return false;
        }
        out->append(entry);
    }
    return true;
}

Mode modeFromJson(const QJsonObject& object, bool* ok)
{
    Mode mode;
    mode.name = object.value(QStringLiteral("name")).toString().trimmed();
    if (mode.name.isEmpty()) {
        mode.name = QStringLiteral("未命名");
    }
    QString error;
    *ok = chainFromJson(object.value(QStringLiteral("chain")), &mode.chain, &error);
    return mode;
}

QVector<ChainEntry> guiChain(const QJsonValue& value)
{
    QVector<ChainEntry> chain;
    for (const QJsonValue& item : value.toArray()) {
        if (!item.isObject()) {
            continue;
        }
        const QJsonObject object = item.toObject();
        ChainEntry entry;
        entry.effect = object.value(QStringLiteral("effect")).toString().trimmed();
        const QJsonObject params = object.value(QStringLiteral("params")).toObject();
        for (auto it = params.constBegin(); it != params.constEnd(); ++it) {
            entry.params.insert(it.key(), it.value().toDouble());
        }
        if (!entry.effect.isEmpty()) {
            chain.append(entry);
        }
    }
    return chain;
}

//! v0.4 GUI 写的 config.json（scalingModes/profiles schema）-> legacy 视图，
//! 让 --dump-config 与 --selftest 反映界面里真实配置。
void applyGuiSchema(const QJsonObject& root, Config* config)
{
    const QVector<ChainEntry> chain = guiChain(root.value(QStringLiteral("chain")));
    if (!chain.isEmpty()) {
        config->chain = chain;
    }
    QVector<Mode> modes;
    for (const QJsonValue& item : root.value(QStringLiteral("scalingModes")).toArray()) {
        if (!item.isObject()) {
            continue;
        }
        const QJsonObject object = item.toObject();
        Mode mode;
        mode.name = object.value(QStringLiteral("name")).toString().trimmed();
        mode.chain = guiChain(object.value(QStringLiteral("effects")));
        if (!mode.name.isEmpty() && !mode.chain.isEmpty()) {
            modes.append(mode);
        }
    }
    if (!modes.isEmpty()) {
        config->modes = modes;
    }
}

} // namespace

QString configFilePath()
{
    QString base = qEnvironmentVariable("XDG_CONFIG_HOME").trimmed();
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.config");
    }
    return QDir(base).absoluteFilePath(QStringLiteral("windowScaling/config.json"));
}

Config defaultConfig()
{
    Config config;
    config.path = configFilePath();

    const ChainEntry bilinear{QStringLiteral("Bilinear"), {}};
    ChainEntry cas{QStringLiteral("CAS/CAS"), {}};
    cas.params.insert(QStringLiteral("sharpness"), 0.4);
    const ChainEntry deband{QStringLiteral("Deband"), {}};

    config.chain = {bilinear, cas};

    Mode plain;
    plain.name = QStringLiteral("Bilinear");
    plain.chain = {bilinear};

    Mode sharp;
    sharp.name = QStringLiteral("Bilinear+CAS");
    sharp.chain = {bilinear, cas};

    Mode full;
    full.name = QStringLiteral("Bilinear+CAS+Deband");
    full.chain = {bilinear, cas, deband};

    config.modes = {plain, sharp, full};
    return config;
}

bool loadConfig(Config* out, QString* error)
{
    Config config = defaultConfig();
    const QString path = configFilePath();
    config.path = path;

    QFile file(path);
    if (!file.exists()) {
        QString writeError;
        if (!saveConfig(config, &writeError) && error) {
            *error = QStringLiteral("已使用内置默认配置，但无法写入 %1：%2").arg(path, writeError);
        }
        *out = config;
        return true;
    }
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = QStringLiteral("无法读取 %1").arg(path);
        }
        *out = config;
        return false;
    }

    QJsonParseError parseError{};
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
    file.close();
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        if (error) {
            *error = QStringLiteral("%1 解析失败：%2（已退回默认配置）")
                         .arg(path, parseError.errorString());
        }
        *out = config;
        return false;
    }

    const QJsonObject root = document.object();
    if (root.contains(QStringLiteral("scalingModes"))) {
        applyGuiSchema(root, &config);
        *out = config;
        return true;
    }

    QString chainError;
    QVector<ChainEntry> chain;
    if (chainFromJson(root.value(QStringLiteral("chain")), &chain, &chainError) && !chain.isEmpty()) {
        config.chain = chain;
    } else if (!chainError.isEmpty() && error) {
        *error = QStringLiteral("顶层 chain 无效：%1（已退回默认链）").arg(chainError);
    }

    const QJsonValue modesValue = root.value(QStringLiteral("modes"));
    if (modesValue.isArray()) {
        QVector<Mode> modes;
        for (const QJsonValue& item : modesValue.toArray()) {
            if (!item.isObject()) {
                continue;
            }
            bool ok = false;
            Mode mode = modeFromJson(item.toObject(), &ok);
            if (ok && !mode.chain.isEmpty()) {
                modes.append(mode);
            }
        }
        if (!modes.isEmpty()) {
            config.modes = modes;
        }
    }

    *out = config;
    return true;
}

bool saveConfig(const Config& config, QString* error)
{
    const QString path = config.path.isEmpty() ? configFilePath() : config.path;
    const QFileInfo info(path);
    if (!QDir().mkpath(info.absolutePath())) {
        if (error) {
            *error = QStringLiteral("无法创建目录 %1").arg(info.absolutePath());
        }
        return false;
    }

    QJsonArray chainArray;
    for (const ChainEntry& entry : config.chain) {
        chainArray.append(entryToJson(entry));
    }
    QJsonArray modesArray;
    for (const Mode& mode : config.modes) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), mode.name);
        QJsonArray entries;
        for (const ChainEntry& entry : mode.chain) {
            entries.append(entryToJson(entry));
        }
        object.insert(QStringLiteral("chain"), entries);
        modesArray.append(object);
    }

    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("chain"), chainArray);
    root.insert(QStringLiteral("modes"), modesArray);

    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = QStringLiteral("无法写入 %1").arg(path);
        }
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    if (!file.commit()) {
        if (error) {
            *error = QStringLiteral("提交 %1 失败").arg(path);
        }
        return false;
    }
    return true;
}

QString configToJson(const Config& config)
{
    QJsonArray chainArray;
    for (const ChainEntry& entry : config.chain) {
        chainArray.append(entryToJson(entry));
    }
    QJsonArray modesArray;
    for (const Mode& mode : config.modes) {
        QJsonObject object;
        object.insert(QStringLiteral("name"), mode.name);
        QJsonArray entries;
        for (const ChainEntry& entry : mode.chain) {
            entries.append(entryToJson(entry));
        }
        object.insert(QStringLiteral("chain"), entries);
        modesArray.append(object);
    }
    QJsonObject root;
    root.insert(QStringLiteral("path"), config.path.isEmpty() ? configFilePath() : config.path);
    root.insert(QStringLiteral("chain"), chainArray);
    root.insert(QStringLiteral("modes"), modesArray);
    return QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented));
}

QVector<magpiefx::EffectOption> toEffectOptions(const QVector<ChainEntry>& chain)
{
    QVector<magpiefx::EffectOption> options;
    options.reserve(chain.size());
    for (const ChainEntry& entry : chain) {
        magpiefx::EffectOption option;
        option.name = entry.effect;
        option.parameters = entry.params;
        option.scalingType = magpiefx::ScalingType::Normal;
        option.scale = QSizeF(1.0, 1.0);
        options.append(option);
    }
    return options;
}

bool parseChainList(const QString& text, QVector<ChainEntry>* out, QString* error)
{
    QVector<ChainEntry> chain;
    const QStringList parts = text.split(QLatin1Char(','));
    for (const QString& part : parts) {
        const QString name = part.trimmed();
        if (name.isEmpty()) {
            continue;
        }
        ChainEntry entry;
        entry.effect = name;
        chain.append(entry);
    }
    if (chain.isEmpty()) {
        if (error) {
            *error = QStringLiteral("--chain 至少需要一个效果名");
        }
        return false;
    }
    *out = chain;
    return true;
}

bool applyParameterSet(const QString& text, QVector<ChainEntry>* chain, QString* error)
{
    const int equal = text.indexOf(QLatin1Char('='));
    if (equal <= 0) {
        if (error) {
            *error = QStringLiteral("--set 需要 <效果名>.<参数名>=<数值>");
        }
        return false;
    }
    const QString left = text.left(equal).trimmed();
    const QString right = text.mid(equal + 1).trimmed();
    const int dot = left.lastIndexOf(QLatin1Char('.'));
    if (dot <= 0 || dot >= left.size() - 1) {
        if (error) {
            *error = QStringLiteral("--set 左侧必须是 <效果名>.<参数名>");
        }
        return false;
    }
    const QString effect = left.left(dot).trimmed();
    const QString param = left.mid(dot + 1).trimmed();
    bool ok = false;
    const double value = right.toDouble(&ok);
    if (!ok) {
        if (error) {
            *error = QStringLiteral("--set 的数值无效：%1").arg(right);
        }
        return false;
    }

    bool applied = false;
    for (ChainEntry& entry : *chain) {
        if (entry.effect.compare(effect, Qt::CaseInsensitive) == 0) {
            entry.params.insert(param, value);
            applied = true;
        }
    }
    if (!applied && error) {
        *error = QStringLiteral("效果链里没有 '%1'").arg(effect);
    }
    return applied;
}

QString chainToString(const QVector<ChainEntry>& chain)
{
    QStringList names;
    for (const ChainEntry& entry : chain) {
        names.append(entry.effect);
    }
    return names.join(QLatin1Char(','));
}

} // namespace ws
