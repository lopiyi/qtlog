#pragma once

#include <memory>

#include <QString>

#include "qtlog/LogLevel.h"
#include "qtlog/SourceLocation.h"
#include "qtlog/qtlog_export.h"

namespace qtlog {

namespace detail {
struct ChannelHandle;
}

class LogHub;

/// 某个日志通道的句柄。
///
/// 值语义：可自由拷贝、可跨线程保存使用（内部是 shared_ptr），拷贝不会复制文件句柄。
///
/// 普通调用（info/warn/...）沿创建时挂载的父链广播：本通道、各级祖先，直到 ALL 与
/// 控制台，每个目标只投递一次。调用 local() 得到专属日志句柄，只进入本通道的
/// 视图和文件，不向任何祖先传播。
///
/// 生命周期：
///  - 通过 createWindowLogger(view) / allLogger() 获得的旧通道沿用兼容语义：
///    注销后已发出的句柄仍可写自己的旧文件和 ALL（直到最后一个副本释放）；
///  - 通过 getOrCreateLogger() 创建的稳定 ID 通道：销毁后旧副本 isValid() 为 false，
///    写入被忽略，不会写入旧文件，也不会污染之后用同一 ID 重建的新通道。
///
/// 本头文件不依赖 spdlog：使用者只需要 Qt。
class QTLOG_API WindowLogger {
public:
    WindowLogger() = default;

    bool isValid() const;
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

    /// 专属日志句柄：只在本通道视图和本通道文件出现，不向上广播、不输出到控制台
    WindowLogger local() const;

    /// 设置本通道（广播 + 专属）的最低级别（logger 级过滤，只影响本通道作为来源的日志）
    void setLevel(LogLevel level) const;

    /// 请求把本通道日志刷到磁盘。异步模式下这是刷新请求，不保证之前的队列已全部完成；
    /// 销毁通道 / shutdown 才是排空屏障。
    void flush() const;

private:
    friend class LogHub;

    WindowLogger(std::shared_ptr<detail::ChannelHandle> handle,
                 QString windowId,
                 bool isLocal);

    std::shared_ptr<detail::ChannelHandle> handle_;
    QString windowId_;
    bool local_ = false;
};

} // namespace qtlog
