#include "shader_cache.h"

#include <QByteArray>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QOpenGLFunctions_4_3_Core>
#include <QSaveFile>
#include <QStandardPaths>

#include <cstring>

namespace magpiefx {
namespace {

constexpr char kMagic[4] = {'W', 'S', 'C', '1'};
constexpr quint32 kSpirvMagic = 0x07230203u;
QString g_dirOverride;
int g_hits = 0;
int g_misses = 0;

QString cacheFilePath(const QString& key)
{
    return QDir(ShaderCache::cacheDirectory()).absoluteFilePath(key + QStringLiteral(".bin"));
}

QString spirvFilePath(const QString& key)
{
    return QDir(ShaderCache::cacheDirectory()).absoluteFilePath(key + QStringLiteral(".spv"));
}

bool supportsProgramBinary(QOpenGLFunctions_4_3_Core* gl)
{
    if (!gl) {
        return false;
    }
    GLint numFormats = 0;
    gl->glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numFormats);
    return numFormats > 0;
}

} // namespace

bool ShaderCache::isEnabled()
{
    return qEnvironmentVariable("WSCALING_DISABLE_SHADER_CACHE") != QLatin1String("1");
}

void ShaderCache::setCacheDirectoryOverride(const QString& dir)
{
    g_dirOverride = dir.trimmed();
}

QString ShaderCache::cacheDirectory()
{
    const QString envDir = qEnvironmentVariable("WSCALING_CACHE_DIR").trimmed();
    if (!envDir.isEmpty()) {
        return QDir(envDir).absolutePath();
    }
    if (!g_dirOverride.isEmpty()) {
        return QDir(g_dirOverride).absolutePath();
    }
    QString base = qEnvironmentVariable("XDG_CACHE_HOME").trimmed();
    if (base.isEmpty()) {
        base = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    }
    if (base.isEmpty()) {
        base = QDir::homePath() + QStringLiteral("/.cache");
    }
    return QDir(base).absoluteFilePath(QStringLiteral("windowScaling/shaders"));
}

QString ShaderCache::computeKey(QOpenGLFunctions_4_3_Core* gl, const QString& passSource)
{
    QByteArray material;
    if (gl) {
        const char* vendor = reinterpret_cast<const char*>(gl->glGetString(GL_VENDOR));
        const char* renderer = reinterpret_cast<const char*>(gl->glGetString(GL_RENDERER));
        const char* version = reinterpret_cast<const char*>(gl->glGetString(GL_VERSION));
        if (vendor) {
            material.append(vendor);
        }
        material.append('\n');
        if (renderer) {
            material.append(renderer);
        }
        material.append('\n');
        if (version) {
            material.append(version);
        }
        material.append('\n');
    }
    material.append(passSource.toUtf8());
    return QString::fromLatin1(
        QCryptographicHash::hash(material, QCryptographicHash::Sha256).toHex());
}

unsigned int ShaderCache::loadProgram(QOpenGLFunctions_4_3_Core* gl, const QString& key)
{
    if (!gl || !isEnabled() || key.isEmpty() || !supportsProgramBinary(gl)) {
        ++g_misses;
        return 0;
    }

    const QString path = cacheFilePath(key);
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        ++g_misses;
        return 0;
    }

    const QByteArray blob = file.readAll();
    file.close();
    if (blob.size() <= 12 || std::memcmp(blob.constData(), kMagic, 4) != 0) {
        QFile::remove(path);
        ++g_misses;
        return 0;
    }

    quint32 format = 0;
    quint32 size = 0;
    std::memcpy(&format, blob.constData() + 4, sizeof(format));
    std::memcpy(&size, blob.constData() + 8, sizeof(size));
    if (size == 0 || blob.size() != static_cast<qsizetype>(12 + size)) {
        QFile::remove(path);
        ++g_misses;
        return 0;
    }

    const GLuint program = gl->glCreateProgram();
    if (program == 0) {
        ++g_misses;
        return 0;
    }
    gl->glProgramBinary(program, static_cast<GLenum>(format), blob.constData() + 12,
                        static_cast<GLsizei>(size));
    GLint linked = 0;
    gl->glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        gl->glDeleteProgram(program);
        QFile::remove(path);
        ++g_misses;
        return 0;
    }
    ++g_hits;
    return program;
}

bool ShaderCache::saveProgram(QOpenGLFunctions_4_3_Core* gl, const QString& key,
                              unsigned int program)
{
    if (!gl || !isEnabled() || key.isEmpty() || program == 0 || !supportsProgramBinary(gl)) {
        return false;
    }

    GLint binaryLength = 0;
    gl->glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &binaryLength);
    if (binaryLength <= 0) {
        return false;
    }

    QByteArray binary(binaryLength, '\0');
    GLenum format = 0;
    GLsizei written = 0;
    gl->glGetProgramBinary(program, binaryLength, &written, &format, binary.data());
    if (written <= 0 || written > binaryLength) {
        return false;
    }

    const QString dir = cacheDirectory();
    if (!QDir().mkpath(dir)) {
        return false;
    }

    const quint32 fmt = static_cast<quint32>(format);
    const quint32 sz = static_cast<quint32>(written);
    QSaveFile file(cacheFilePath(key));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(kMagic, 4);
    file.write(reinterpret_cast<const char*>(&fmt), sizeof(fmt));
    file.write(reinterpret_cast<const char*>(&sz), sizeof(sz));
    file.write(binary.constData(), written);
    return file.commit();
}

QByteArray ShaderCache::loadSpirv(const QString& key)
{
    if (!isEnabled() || key.isEmpty()) {
        return QByteArray();
    }

    const QString path = spirvFilePath(key);
    QFile file(path);
    if (!file.exists() || !file.open(QIODevice::ReadOnly)) {
        ++g_misses;
        return QByteArray();
    }

    const QByteArray bytes = file.readAll();
    file.close();
    if (bytes.size() < 20 || (bytes.size() % 4) != 0) {
        QFile::remove(path);
        ++g_misses;
        return QByteArray();
    }
    quint32 magic = 0;
    std::memcpy(&magic, bytes.constData(), sizeof(magic));
    if (magic != kSpirvMagic) {
        QFile::remove(path);
        ++g_misses;
        return QByteArray();
    }
    ++g_hits;
    return bytes;
}

bool ShaderCache::saveSpirv(const QString& key, const QByteArray& spirv)
{
    if (!isEnabled() || key.isEmpty() || spirv.size() < 20 || (spirv.size() % 4) != 0) {
        return false;
    }
    quint32 magic = 0;
    std::memcpy(&magic, spirv.constData(), sizeof(magic));
    if (magic != kSpirvMagic) {
        return false;
    }

    const QString dir = cacheDirectory();
    if (!QDir().mkpath(dir)) {
        return false;
    }

    QSaveFile file(spirvFilePath(key));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.write(spirv);
    return file.commit();
}

bool ShaderCache::clear()
{
    const QString dirPath = cacheDirectory();
    QDir dir(dirPath);
    if (!dir.exists()) {
        return true;
    }
    bool ok = true;
    QDirIterator it(dirPath, QStringList{QStringLiteral("*.bin"), QStringLiteral("*.spv")},
                    QDir::Files);
    while (it.hasNext()) {
        if (!QFile::remove(it.next())) {
            ok = false;
        }
    }
    return ok;
}

ShaderCacheStats ShaderCache::stats()
{
    ShaderCacheStats out;
    out.hits = g_hits;
    out.misses = g_misses;
    const QString dirPath = cacheDirectory();
    if (QDir(dirPath).exists()) {
        QDirIterator it(dirPath, QStringList{QStringLiteral("*.bin"), QStringLiteral("*.spv")},
                        QDir::Files);
        while (it.hasNext()) {
            it.next();
            const QFileInfo info = it.fileInfo();
            ++out.entries;
            out.bytes += info.size();
        }
    }
    return out;
}

void ShaderCache::resetStats()
{
    g_hits = 0;
    g_misses = 0;
}

} // namespace magpiefx
