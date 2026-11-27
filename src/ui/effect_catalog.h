#pragma once

#include "parser.h"

#include <QElapsedTimer>
#include <QStringList>
#include <QVector>

namespace ws::ui {

//! 按目录分组的效果（name 为空 = 效果根目录下的效果）。
struct EffectGroup {
    QString name;
    QVector<magpiefx::EffectEntry> entries;
};

//! 效果扫描结果：只用 parseHeaderOnly，界面秒开。
class EffectCatalog {
public:
    void rescan();

    const QVector<magpiefx::EffectEntry>& entries() const { return m_entries; }
    QVector<EffectGroup> groups() const;
    const magpiefx::EffectEntry* find(const QString& name) const;

    qint64 scanMilliseconds() const { return m_scanMs; }
    const QStringList& roots() const { return m_roots; }

private:
    QVector<magpiefx::EffectEntry> m_entries;
    QStringList m_roots;
    qint64 m_scanMs = 0;
};

} // namespace ws::ui
