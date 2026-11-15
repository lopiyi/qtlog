#pragma once

#include <atomic>
#include <deque>
#include <memory>
#include <mutex>

#include <QObject>
#include <QString>
#include <QVector>

#include <spdlog/sinks/base_sink.h>

#include "DisplayNameMap.h"
#include "qtlog/LogMessage.h"

namespace qtlog {

/// 把 spdlog 的日志投递到 Qt 世界的 sink。
///
/// 它只 emit 信号、不碰任何控件，因此可以在任意线程被安全调用；
/// 由 Qt 的队列连接把 LogMessage 送到 GUI 线程，再由 LogWindow 渲染。
///
/// 没有视图连接时（纯后台/服务模式）会被置为 inactive，直接跳过 ——
/// 省掉每条日志的 QString 构造与信号投递开销。
class QtLogSink : public QObject, public spdlog::sinks::base_sink<std::mutex> {
    Q_OBJECT

public:
    explicit QtLogSink(QString windowId,
                       std::shared_ptr<detail::DisplayNameMap> displayNames = {},
                       QObject *parent = nullptr);

    /// 视图数量；LogHub 绑定/解绑视图时调用。为 0 且没有回放缓冲时跳过构造消息。
    void addView() { viewCount_.fetch_add(1, std::memory_order_relaxed); }
    void removeView();
    bool isActive() const { return viewCount_.load(std::memory_order_relaxed) > 0; }

    /// 环形回放缓冲：保留最近 count 条（0 = 关闭）。
    /// 即使当前没有视图也继续缓存，供之后绑定的视图回放。
    void setReplayBufferSize(int count);
    int replayBufferSize() const { return replayLimit_.load(std::memory_order_relaxed); }

    /// 当前缓冲快照（线程安全）。LogHub 在视图绑定时用来回放历史。
    QVector<LogMessage> recentMessages() const;

signals:
    void messageLogged(const qtlog::LogMessage &message);

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override;
    void flush_() override;

private:
    QString windowId_;
    std::shared_ptr<detail::DisplayNameMap> displayNames_;
    std::atomic<int> viewCount_{0};
    std::atomic<int> replayLimit_{0};
    std::atomic<quint64> nextSequence_{0};
    mutable std::mutex replayMutex_;
    std::deque<LogMessage> replay_; ///< 由 replayMutex_ 保护
};

} // namespace qtlog
