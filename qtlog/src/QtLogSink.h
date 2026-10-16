#pragma once

#include <atomic>
#include <mutex>

#include <QObject>
#include <QString>

#include <spdlog/sinks/base_sink.h>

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
    explicit QtLogSink(QString windowId, QObject *parent = nullptr);

    /// 有视图连接时为 true；LogHub 在绑定/解绑视图时调用
    void setActive(bool active) { active_.store(active, std::memory_order_relaxed); }
    bool isActive() const { return active_.load(std::memory_order_relaxed); }

signals:
    void messageLogged(const qtlog::LogMessage &message);

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override;
    void flush_() override;

private:
    QString windowId_;
    std::atomic<bool> active_{false};
};

} // namespace qtlog
