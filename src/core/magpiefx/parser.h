#pragma once

#include "effect_desc.h"

#include <QString>
#include <QVector>

namespace magpiefx {

//! 一条解析/校验错误。line 从 1 开始；toString() 给出 "文件:行号: 原因"。
struct ParseError {
    int line = 0;
    QString file;
    QString message;

    QString toString() const;
};

struct ParseResult {
    bool ok = false;
    QVector<ParseError> errors;

    QString toString() const;
};

//! 完整解析：头部 + 参数 + 纹理 + 采样器 + 全部通道 + COMMON。
ParseResult parseEffectText(const QString& text, const QString& sourcePath, EffectDesc* out);

//! 只解析到第一个 //!PASS 之前（供 UI 秒开）。
ParseResult parseHeaderOnly(const QString& text, const QString& sourcePath, EffectDesc* out);

//! 扫描结果。desc 来自 parseHeaderOnly；执行时用 loadEffect 做完整解析。
struct EffectEntry {
    QString name;
    QString path;
    EffectDesc desc;
    bool headerOk = false;
    int passCount = 0;

    bool operator<(const EffectEntry& other) const;
};

QString builtinEffectsDir();
QString userEffectsDir();

QVector<EffectEntry> scanDirectory(const QString& rootDir);
QVector<EffectEntry> scanDirectories(const QStringList& roots);
QVector<EffectEntry> scanDefaultDirectories();

const EffectEntry* findEffect(const QVector<EffectEntry>& catalog, const QString& name);
bool loadEffect(const EffectEntry& entry, EffectDesc* out, ParseResult* result);

QString hashSource(const QString& text);
QString effectNameForPath(const QString& rootDir, const QString& filePath);

} // namespace magpiefx
