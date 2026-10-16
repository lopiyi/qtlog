#include "QtLogSink.h"

#include <chrono>

#include "LogLevelMap.h"

namespace qtlog {

QtLogSink::QtLogSink(QString windowId, QObject *parent)
    : QObject(parent)
    , windowId_(std::move(windowId))
{
}

void QtLogSink::sink_it_(const spdlog::details::log_msg &msg)
{
    if (!active_.load(std::memory_order_relaxed)) {
        return; // 没有视图连接：不必构造 LogMessage、也不必投递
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

    message.loggerName = source;
    message.text = QString::fromUtf8(msg.payload.data(), static_cast<int>(msg.payload.size()));
    message.level = detail::fromSpdlog(msg.level);
    message.threadId = static_cast<qint64>(msg.thread_id);

    const auto sinceEpoch = msg.time.time_since_epoch();
    const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(sinceEpoch).count();
    message.time = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(millis));

    // 跨线程时 Qt 会自动走队列连接；GUI 线程里则是直接调用
    emit messageLogged(message);
}

void QtLogSink::flush_()
{
    // 无需处理：消息已经 emit 出去
}

} // namespace qtlog
