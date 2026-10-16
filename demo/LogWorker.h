#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

/// 一个后台工作线程：周期性回调 tick()，用来验证
/// “日志来自非 GUI 线程” 和 “多个窗口并发写总日志文件”。
class LogWorker {
public:
    using Tick = std::function<void()>;

    explicit LogWorker(Tick tick);
    ~LogWorker();

    void start(int intervalMs);
    void stop();

private:
    void run();

    Tick tick_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int> intervalMs_{300};
    std::mutex mutex_;
    std::condition_variable cv_;
};
