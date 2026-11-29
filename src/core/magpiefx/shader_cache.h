#pragma once

//! 着色器二进制磁盘缓存：按 GPU 厂商/渲染器/版本 + 生成的 GLSL 源码 SHA-256 缓存 GL program binary。

#include <QString>

QT_BEGIN_NAMESPACE
class QOpenGLFunctions_4_3_Core;
QT_END_NAMESPACE

namespace magpiefx {

struct ShaderCacheStats {
    int hits = 0;
    int misses = 0;
    int entries = 0;
    qint64 bytes = 0;
};

class ShaderCache {
public:
    static bool isEnabled();
    static void setCacheDirectoryOverride(const QString& dir);
    static QString cacheDirectory();
    static QString computeKey(QOpenGLFunctions_4_3_Core* gl, const QString& passSource);

    //! 从磁盘缓存加载并校验 program；失败返回 0（损坏文件会自动删除）。
    static unsigned int loadProgram(QOpenGLFunctions_4_3_Core* gl, const QString& key);

    //! 把已链接的 program 写入磁盘缓存（原子写）。
    static bool saveProgram(QOpenGLFunctions_4_3_Core* gl, const QString& key,
                            unsigned int program);

    //! SPIR-V 编译结果缓存（.spv 原始字节码；绕过 Mesa glGetProgramBinary 对 SPIR-V 的兼容缺陷）。
    static QByteArray loadSpirv(const QString& key);
    static bool saveSpirv(const QString& key, const QByteArray& spirv);

    static bool clear();
    static ShaderCacheStats stats();
    static void resetStats();
};

} // namespace magpiefx
