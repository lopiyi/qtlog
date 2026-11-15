#pragma once

/// 源码位置（文件 / 行号 / 函数名）。
///
/// 通常不需要手工构造：用 QTLOG_INFO / QTLOG_WARN 等宏，位置会在调用点自动填好。
/// 需要自己包装日志函数时，可以把 SourceLocation 显式传给
/// WindowLogger::log(level, message, source)。
namespace qtlog {

struct SourceLocation {
    const char *file = nullptr;      ///< 文件名（通常来自 __FILE__，可能是相对/绝对路径）
    int line = 0;                    ///< 行号（__LINE__），0 = 未知
    const char *function = nullptr;  ///< 函数名（__func__）

    bool isValid() const { return file != nullptr || function != nullptr; }
};

} // namespace qtlog

/// 调用点的源码位置。只能在宏里使用（__FILE__ / __LINE__ 在调用点展开）。
#define QTLOG_SOURCE_LOCATION ::qtlog::SourceLocation{__FILE__, __LINE__, __func__}
#define QTLOG_HERE QTLOG_SOURCE_LOCATION

/// 带源码位置的日志宏。logger 可以是 WindowLogger、wlog.local() 或 hub.allLogger()。
///
/// @code
///   QTLOG_INFO(wlog, QStringLiteral("采集完成"));
///   QTLOG_LOG(wlog.local(), qtlog::LogLevel::Warn, text);
/// @endcode
#define QTLOG_LOG(logger, level, message) \
    (logger).log((level), (message), QTLOG_SOURCE_LOCATION)
#define QTLOG_TRACE(logger, message) (logger).trace((message), QTLOG_SOURCE_LOCATION)
#define QTLOG_DEBUG(logger, message) (logger).debug((message), QTLOG_SOURCE_LOCATION)
#define QTLOG_INFO(logger, message) (logger).info((message), QTLOG_SOURCE_LOCATION)
#define QTLOG_WARN(logger, message) (logger).warn((message), QTLOG_SOURCE_LOCATION)
#define QTLOG_ERROR(logger, message) (logger).error((message), QTLOG_SOURCE_LOCATION)
#define QTLOG_CRITICAL(logger, message) (logger).critical((message), QTLOG_SOURCE_LOCATION)
