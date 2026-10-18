#include "effect_catalog.h"

#include <QElapsedTimer>
#include <QHash>

#include <algorithm>

namespace ws::ui {

void EffectCatalog::rescan()
{
    m_roots = {magpiefx::builtinEffectsDir(), magpiefx::userEffectsDir()};

    QElapsedTimer clock;
    clock.start();
    m_entries = magpiefx::scanDirectories(m_roots);
    m_scanMs = clock.elapsed();

    std::sort(m_entries.begin(), m_entries.end());
}

QVector<EffectGroup> EffectCatalog::groups() const
{
    QVector<EffectGroup> groups;
    QHash<QString, int> index;

    // 顶层效果先出现，子目录按首次出现顺序追加。
    auto bucket = [&groups, &index](const QString& name) -> EffectGroup& {
        const auto it = index.constFind(name);
        if (it != index.constEnd()) {
            return groups[it.value()];
        }
        EffectGroup group;
        group.name = name;
        groups.append(group);
        index.insert(name, groups.size() - 1);
        return groups.last();
    };

    bucket(QString());
    for (const magpiefx::EffectEntry& entry : m_entries) {
        const int slash = entry.name.indexOf(QLatin1Char('/'));
        const QString group = slash > 0 ? entry.name.left(slash) : QString();
        bucket(group).entries.append(entry);
    }
    return groups;
}

const magpiefx::EffectEntry* EffectCatalog::find(const QString& name) const
{
    return magpiefx::findEffect(m_entries, name);
}

} // namespace ws::ui
