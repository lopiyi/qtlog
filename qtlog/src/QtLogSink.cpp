#include "QtLogSink.h"

#include <chrono>

#include "LogLevelMap.h"

namespace qtlog {

QtLogSink::QtLogSink(QString windowId,
                     std::shared_ptr<detail::DisplayNameMap> displayNames,
                     QObject *parent)
    : QObject(parent)
    , windowId_(std::move(windowId))
    , displayNames_(std::move(displayNames))
{
}

void QtLogSink::setReplayBufferSize(int count)
{
    const int limit = qMax(0, count);
    replayLimit_.store(limit, std::memory_order_relaxed);
    if (limit == 0) {
        std::lock_guard<std::mutex> lock(replayMutex_);
        replay_.clear();
    }
}

QVector<LogMessage> QtLogSink::recentMessages() const
{
    std::lock_guard<std::mutex> lock(replayMutex_);
    QVector<LogMessage> messages;
    messages.reserve(static_cast<int>(replay_.size()));
    for (const LogMessage &stored : replay_) {
        LogMessage message = stored;
        // 回放时按当前显示名重新映射，改名后重建视图也能看到新名字
        message.sourceName = displayNames_ ? displayNames_->nameFor(message.windowId)
                                           : message.windowId;
        messages.append(message);
    }
    return messages;
}

void QtLogSink::removeView()
{
    int current = viewCount_.load(std::memory_order_relaxed);
    while (current > 0
           && !viewCount_.compare_exchange_weak(current, current - 1,
                                                std::memory_order_relaxed)) {
    }
}

void QtLogSink::sink_it_(const spdlog::details::log_msg &msg)
{
    const bool hasView = viewCount_.load(std::memory_order_relaxed) > 0;
    const int replayLimit = replayLimit_.load(std::memory_order_relaxed);
    if (!hasView && replayLimit <= 0) {
        return; // 既没有视图、也不缓存：不必构造 LogMessage、也不必投递
    }

    LogMessage message;

    // 来源窗口从 logger 名推断：
    // 窗口广播 logger 名 = 窗口 id；专属 logger 名 = "<窗口id>.local"；总日志 logger 名 = "ALL"。
    // 注意总视图的 sink 是所有窗口共享的，所以不能使用构造时固定的 windowId_。
    QString source = QString::fromUtf8(msg.logger_name.data(), static_cast<int>(msg.logger_name.size()));
    message.localOnly = source.endsWith(QLatin1String(".local"));
    if (message.localOnly) {
        source.chop(QLatin1String(".local").size());
    }
    message.windowId = source.isEmpty() ? windowId_ : source;
    message.sourceName = displayNames_ ? displayNames_->nameFor(message.windowId)
                                       : message.windowId;

    message.loggerName = source;
    message.text = QString::fromUtf8(msg.payload.data(), static_cast<int>(msg.payload.size()));
    message.level = detail::fromSpdlog(msg.level);
    message.threadId = static_cast<qint64>(msg.thread_id);

    // 源码位置：只有用 QTLOG_INFO 等宏（或显式传 SourceLocation）时才有值
    if (msg.source.filename) {
        message.sourceFile = QString::fromUtf8(msg.source.filename);
    }
    if (msg.source.funcname) {
        message.sourceFunction = QString::fromUtf8(msg.source.funcname);
    }
    message.sourceLine = msg.source.line;

    // 时间必须在写入环形缓冲之前填好，否则回放出来的历史时间戳是空的
    const auto sinceEpoch = msg.time.time_since_epoch();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(sinceEpoch).count();
    message.time = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(millis));
    message.sequence = nextSequence_.fetch_add(1, std::memory_order_relaxed) + 1;

    if (replayLimit > 0) {
        std::lock_guard<std::mutex> lock(replayMutex_);
        replay_.push_back(message);
        while (static_cast<int>(replay_.size()) > replayLimit) {
            replay_.pop_front();
        }
    }

    // 跨线程时 Qt 会自动走队列连接；GUI 线程里则是直接调用
    if (hasView) {
        emit messageLogged(message);
    }
}

void QtLogSink::flush_()
{
    // 无需处理：消息已经 emit 出去
}

} // namespace qtlog
