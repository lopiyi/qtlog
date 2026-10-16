#pragma once

#include <QString>

namespace qtlog {

/// 日志级别，与 spdlog 的级别一一对应。
enum class LogLevel {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Critical,
    Off          ///< 关闭（仅用于设置最低级别）
};

inline QString logLevelName(LogLevel level)
{
    switch (level) {
    case LogLevel::Trace:    return QStringLiteral("TRACE");
    case LogLevel::Debug:    return QStringLiteral("DEBUG");
    case LogLevel::Info:     return QStringLiteral("INFO");
    case LogLevel::Warn:     return QStringLiteral("WARN");
    case LogLevel::Error:    return QStringLiteral("ERROR");
    case LogLevel::Critical: return QStringLiteral("CRITICAL");
    case LogLevel::Off:      return QStringLiteral("OFF");
    }
    return QStringLiteral("?");
}

inline LogLevel logLevelFromName(const QString &name, bool *ok = nullptr)
{
    const QString key = name.trimmed().toUpper();
    const struct { const char *name; LogLevel level; } table[] = {
        {"TRACE", LogLevel::Trace},
        {"DEBUG", LogLevel::Debug},
        {"INFO", LogLevel::Info},
        {"WARN", LogLevel::Warn},
        {"WARNING", LogLevel::Warn},
        {"ERR", LogLevel::Error},
        {"ERROR", LogLevel::Error},
        {"CRITICAL", LogLevel::Critical},
        {"FATAL", LogLevel::Critical},
        {"OFF", LogLevel::Off},
    };
    for (const auto &entry : table) {
        if (key == QLatin1String(entry.name)) {
            if (ok) *ok = true;
            return entry.level;
        }
    }
    if (ok) *ok = false;
    return LogLevel::Trace;
}

} // namespace qtlog
