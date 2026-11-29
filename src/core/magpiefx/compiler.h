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
    bool usedFp16Spirv = false;

    bool ok() const { return errors.isEmpty() && !programs.isEmpty(); }
};

//! 检查当前 GL 上下文及外部工具（glslangValidator）是否支持 SPIR-V FP16 路径。
bool supportsSpirvFp16(QOpenGLFunctions_4_3_Core* gl);

//! 生成某个通道的完整 GLSL compute 源码（spirvFp16=true 时生成 Vulkan/OpenGL 兼容的 GLSL 450 + float16_t）。
//! generatedToFileLine 非空时，第 i 项对应生成源码第 i+1 行的源文件行号（0 = 引擎前言）。
//! inlineOption 非空时将参数折叠为编译期 const 常量而非 uniform。
QString generatePassSource(const EffectDesc& desc, int passIndex,
                           QVector<int>* generatedToFileLine = nullptr,
                           const EffectOption* inlineOption = nullptr,
                           bool spirvFp16 = false);

//! 编译并链接全部通道。dumpShaders 为真时把源码写到 /tmp/wsfx/。
//! inlineOption 非空时启用参数内联常量折叠。
CompiledEffect compileEffect(QOpenGLFunctions_4_3_Core* gl, const EffectDesc& desc,
                             bool dumpShaders = false,
                             const EffectOption* inlineOption = nullptr);

void releasePrograms(QOpenGLFunctions_4_3_Core* gl, CompiledEffect* compiled);

} // namespace magpiefx
