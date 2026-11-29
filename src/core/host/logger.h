#pragma once

#include <QString>

namespace ws {

enum class LogLevel {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
};

//! 轮转文件日志器：线程安全写 $XDG_DATA_HOME/windowScaling/logs/ws.log（按大小轮转并安装 Qt 消息钩子）。
class Logger {
public:
    static bool init(const QString& logDir, LogLevel level = LogLevel::Info,
                     qint64 maxBytes = 2 * 1024 * 1024, int maxFiles = 5);
    static void shutdown();

    static void setLevel(LogLevel level);
    static LogLevel level();

    static QString logDirectory();
    static QString currentLogFile();

    static void log(LogLevel level, const QString& category, const QString& message);
    static LogLevel levelFromName(const QString& name);
    static QString levelName(LogLevel level);
};

} // namespace ws
