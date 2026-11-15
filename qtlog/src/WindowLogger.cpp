#include "qtlog/WindowLogger.h"

#include <spdlog/spdlog.h>

#include "LogLevelMap.h"

namespace qtlog {

WindowLogger::WindowLogger(std::shared_ptr<spdlog::logger> broadcast,
                           std::shared_ptr<spdlog::logger> local,
                           QString windowId,
                           bool isLocal)
    : broadcast_(std::move(broadcast))
    , localLogger_(std::move(local))
    , windowId_(std::move(windowId))
    , local_(isLocal)
{
}

void WindowLogger::log(LogLevel level, const QString &message) const
{
    log(level, message, SourceLocation{});
}

void WindowLogger::log(LogLevel level, const QString &message, const SourceLocation &source) const
{
    const std::shared_ptr<spdlog::logger> &target = local_ ? localLogger_ : broadcast_;
    if (!target) {
        return;
    }
    const auto spdLevel = detail::toSpdlog(level);
    if (!target->should_log(spdLevel)) {
        return;
    }
    const QByteArray utf8 = message.toUtf8();
    target->log(spdlog::source_loc{source.file, source.line, source.function},
                spdLevel,
                spdlog::string_view_t(utf8.constData(), static_cast<size_t>(utf8.size())));
}

WindowLogger WindowLogger::local() const
{
    if (!localLogger_) {
        return WindowLogger();
    }
    return WindowLogger(localLogger_, localLogger_, windowId_, true);
}

void WindowLogger::setLevel(LogLevel level) const
{
    const auto spdLevel = detail::toSpdlog(level);
    if (broadcast_) {
        broadcast_->set_level(spdLevel);
    }
    if (localLogger_) {
        localLogger_->set_level(spdLevel);
    }
}

void WindowLogger::flush() const
{
    if (broadcast_) {
        broadcast_->flush();
    }
    if (localLogger_ && localLogger_ != broadcast_) {
        localLogger_->flush();
    }
}

} // namespace qtlog
