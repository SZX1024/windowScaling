#include "logger.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>

#include <cstdio>

namespace ws {
namespace {

struct LoggerState {
    QMutex mutex;
    bool initialized = false;
    QString dir;
    QString filePath;
    LogLevel minLevel = LogLevel::Info;
    qint64 maxBytes = 2 * 1024 * 1024;
    int maxFiles = 5;
    QFile file;
    QtMessageHandler prevHandler = nullptr;
};

LoggerState& state()
{
    static LoggerState s;
    return s;
}

const char* levelTag(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug:
        return "DEBUG";
    case LogLevel::Info:
        return "INFO";
    case LogLevel::Warning:
        return "WARN";
    case LogLevel::Error:
        return "ERROR";
    }
    return "INFO";
}

void rotateLocked(LoggerState& s)
{
    if (s.file.isOpen()) {
        s.file.flush();
        s.file.close();
    }
    const int keep = qMax(1, s.maxFiles);
    const QString oldest = QStringLiteral("%1.%2").arg(s.filePath).arg(keep - 1);
    if (QFileInfo::exists(oldest)) {
        QFile::remove(oldest);
    }
    for (int i = keep - 2; i >= 1; --i) {
        const QString src = QStringLiteral("%1.%2").arg(s.filePath).arg(i);
        const QString dst = QStringLiteral("%1.%2").arg(s.filePath).arg(i + 1);
        if (QFileInfo::exists(src)) {
            QFile::remove(dst);
            QFile::rename(src, dst);
        }
    }
    if (QFileInfo::exists(s.filePath)) {
        if (keep > 1) {
            const QString first = QStringLiteral("%1.1").arg(s.filePath);
            QFile::remove(first);
            QFile::rename(s.filePath, first);
        } else {
            QFile::remove(s.filePath);
        }
    }
    s.file.setFileName(s.filePath);
    if (!s.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        return;
    }
}

void writeLocked(LoggerState& s, LogLevel level, const QString& category, const QString& message)
{
    if (!s.initialized || static_cast<int>(level) < static_cast<int>(s.minLevel)) {
        return;
    }
    if (!s.file.isOpen()) {
        s.file.setFileName(s.filePath);
        if (!s.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
            return;
        }
    }
    if (s.maxBytes > 0 && s.file.size() >= s.maxBytes) {
        rotateLocked(s);
    }
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"));
    const QString cat = category.isEmpty() ? QStringLiteral("ws") : category;
    const QByteArray line = QStringLiteral("[%1] [%2] [%3] %4\n")
                                .arg(stamp, QLatin1String(levelTag(level)), cat, message)
                                .toUtf8();
    s.file.write(line);
    s.file.flush();
}

void qtMessageHandler(QtMsgType type, const QMessageLogContext& ctx, const QString& msg)
{
    LogLevel lvl = LogLevel::Info;
    switch (type) {
    case QtDebugMsg:
        lvl = LogLevel::Debug;
        break;
    case QtInfoMsg:
        lvl = LogLevel::Info;
        break;
    case QtWarningMsg:
        lvl = LogLevel::Warning;
        break;
    case QtCriticalMsg:
    case QtFatalMsg:
        lvl = LogLevel::Error;
        break;
    }
    const QString cat = ctx.category ? QString::fromUtf8(ctx.category) : QStringLiteral("qt");
    Logger::log(lvl, cat, msg);
    if (type == QtCriticalMsg || type == QtFatalMsg) {
        std::fprintf(stderr, "%s\n", msg.toUtf8().constData());
        std::fflush(stderr);
    }
}

} // namespace

bool Logger::init(const QString& logDir, LogLevel level, qint64 maxBytes, int maxFiles)
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    if (s.file.isOpen()) {
        s.file.flush();
        s.file.close();
    }
    QDir().mkpath(logDir);
    s.dir = QDir(logDir).absolutePath();
    s.filePath = QDir(s.dir).absoluteFilePath(QStringLiteral("ws.log"));
    s.minLevel = level;
    s.maxBytes = maxBytes > 0 ? maxBytes : (2 * 1024 * 1024);
    s.maxFiles = qMax(1, maxFiles);
    s.file.setFileName(s.filePath);
    if (!s.file.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text)) {
        s.initialized = false;
        return false;
    }
    if (!s.initialized) {
        s.prevHandler = qInstallMessageHandler(qtMessageHandler);
    }
    s.initialized = true;
    writeLocked(s, LogLevel::Info, QStringLiteral("logger"),
                QStringLiteral("日志已初始化 level=%1 path=%2")
                    .arg(levelName(s.minLevel), s.filePath));
    return true;
}

void Logger::shutdown()
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    if (s.initialized) {
        qInstallMessageHandler(s.prevHandler);
        s.prevHandler = nullptr;
        s.initialized = false;
    }
    if (s.file.isOpen()) {
        s.file.flush();
        s.file.close();
    }
}

void Logger::setLevel(LogLevel level)
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    s.minLevel = level;
}

LogLevel Logger::level()
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    return s.minLevel;
}

QString Logger::logDirectory()
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    return s.dir;
}

QString Logger::currentLogFile()
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    return s.filePath;
}

void Logger::log(LogLevel level, const QString& category, const QString& message)
{
    LoggerState& s = state();
    QMutexLocker locker(&s.mutex);
    writeLocked(s, level, category, message);
}

LogLevel Logger::levelFromName(const QString& name)
{
    const QString lower = name.trimmed().toLower();
    if (lower == QLatin1String("debug")) {
        return LogLevel::Debug;
    }
    if (lower == QLatin1String("warning") || lower == QLatin1String("warn")) {
        return LogLevel::Warning;
    }
    if (lower == QLatin1String("error") || lower == QLatin1String("err")) {
        return LogLevel::Error;
    }
    return LogLevel::Info;
}

QString Logger::levelName(LogLevel level)
{
    switch (level) {
    case LogLevel::Debug:
        return QStringLiteral("debug");
    case LogLevel::Info:
        return QStringLiteral("info");
    case LogLevel::Warning:
        return QStringLiteral("warning");
    case LogLevel::Error:
        return QStringLiteral("error");
    }
    return QStringLiteral("info");
}

} // namespace ws
