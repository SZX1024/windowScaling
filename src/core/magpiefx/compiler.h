#pragma once

#include "effect_desc.h"

#include <QString>
#include <QVector>

QT_BEGIN_NAMESPACE
class QOpenGLFunctions_4_3_Core;
QT_END_NAMESPACE

namespace magpiefx {

//! 一个通道的编译失败信息。log 已附带"生成源码行号 -> 源文件行号"的映射。
struct CompileError {
    int passIndex = 0;
    QString log;
    QString generatedSource;
    QString lineMapping;
    QVector<int> logLineNumbers;
};

struct CompiledEffect {
    QVector<unsigned int> programs;
    QVector<CompileError> errors;

    bool ok() const { return errors.isEmpty() && !programs.isEmpty(); }
};

//! 生成某个通道的完整 GLSL 430 compute 源码。
//! generatedToFileLine 非空时，第 i 项对应生成源码第 i+1 行的源文件行号（0 = 引擎前言）。
QString generatePassSource(const EffectDesc& desc, int passIndex,
                           QVector<int>* generatedToFileLine = nullptr);

//! 编译并链接全部通道。dumpShaders 为真时把源码写到 /tmp/wsfx/。
CompiledEffect compileEffect(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc,
                             bool dumpShaders = false);

void releasePrograms(QOpenGLFunctions_4_3_Core* gl, CompiledEffect* compiled);

} // namespace magpiefx
