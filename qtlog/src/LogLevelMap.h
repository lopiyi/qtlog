#pragma once

#include <spdlog/common.h>

#include "qtlog/LogLevel.h"

namespace qtlog {
namespace detail {

inline spdlog::level::level_enum toSpdlog(LogLevel level)
{
    switch (level) {
    case LogLevel::Trace:    return spdlog::level::trace;
    case LogLevel::Debug:    return spdlog::level::debug;
    case LogLevel::Info:     return spdlog::level::info;
    case LogLevel::Warn:     return spdlog::level::warn;
    case LogLevel::Error:    return spdlog::level::err;
    case LogLevel::Critical: return spdlog::level::critical;
    case LogLevel::Off:      return spdlog::level::off;
    }
    return spdlog::level::info;
}

inline LogLevel fromSpdlog(spdlog::level::level_enum level)
{
    switch (level) {
    case spdlog::level::trace:    return LogLevel::Trace;
    case spdlog::level::debug:    return LogLevel::Debug;
    case spdlog::level::info:     return LogLevel::Info;
    case spdlog::level::warn:     return LogLevel::Warn;
    case spdlog::level::err:      return LogLevel::Error;
    case spdlog::level::critical: return LogLevel::Critical;
    case spdlog::level::off:      return LogLevel::Off;
    default:                      return LogLevel::Info;
    }
}

} // namespace detail
} // namespace qtlog
