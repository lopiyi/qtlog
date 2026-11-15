#pragma once

#include <memory>

#include <QString>

#include "qtlog/LogLevel.h"
#include "qtlog/SourceLocation.h"
#include "qtlog/qtlog_export.h"

namespace spdlog { class logger; }

namespace qtlog {

class LogHub;

/// 某个窗口的日志句柄。
///
/// 值语义：可自由拷贝、可跨线程保存使用（内部是 shared_ptr），拷贝不会复制文件句柄。
///
/// 默认调用（info/warn/...）是**广播日志**，会同时进入：
///   本窗口视图、本窗口日志文件、总日志窗口、总日志文件、控制台（若打开）。
/// 调用 local() 得到**专属日志**句柄，只会进入：
///   本窗口视图、本窗口日志文件。
///
/// 本头文件不依赖 spdlog：使用者只需要 Qt。
class QTLOG_API WindowLogger {
public:
    WindowLogger() = default;

    bool isValid() const { return static_cast<bool>(broadcast_); }
    QString windowId() const { return windowId_; }
    bool isLocal() const { return local_; }

    void log(LogLevel level, const QString &message) const;
    /// 带源码位置的重载。一般不用直接调用：QTLOG_INFO 等宏会在调用点自动填位置。
    void log(LogLevel level, const QString &message, const SourceLocation &source) const;

    void trace(const QString &message) const { log(LogLevel::Trace, message); }
    void debug(const QString &message) const { log(LogLevel::Debug, message); }
    void info(const QString &message) const { log(LogLevel::Info, message); }
    void warn(const QString &message) const { log(LogLevel::Warn, message); }
    void error(const QString &message) const { log(LogLevel::Error, message); }
    void critical(const QString &message) const { log(LogLevel::Critical, message); }

    void trace(const QString &message, const SourceLocation &source) const { log(LogLevel::Trace, message, source); }
    void debug(const QString &message, const SourceLocation &source) const { log(LogLevel::Debug, message, source); }
    void info(const QString &message, const SourceLocation &source) const { log(LogLevel::Info, message, source); }
    void warn(const QString &message, const SourceLocation &source) const { log(LogLevel::Warn, message, source); }
    void error(const QString &message, const SourceLocation &source) const { log(LogLevel::Error, message, source); }
    void critical(const QString &message, const SourceLocation &source) const { log(LogLevel::Critical, message, source); }

    /// 专属日志句柄：只在本窗口视图显示 + 写本窗口日志文件
    WindowLogger local() const;

    /// 设置本窗口（广播 + 专属）的最低级别
    void setLevel(LogLevel level) const;

    /// 立即把本窗口的日志刷到磁盘
    void flush() const;

private:
    friend class LogHub;

    WindowLogger(std::shared_ptr<spdlog::logger> broadcastLogger,
                 std::shared_ptr<spdlog::logger> localLogger,
                 QString windowId,
                 bool isLocal);

    std::shared_ptr<spdlog::logger> broadcast_;
    std::shared_ptr<spdlog::logger> localLogger_;
    QString windowId_;
    bool local_ = false;
};

} // namespace qtlog
