#include "LogWorker.h"

#include <chrono>

LogWorker::LogWorker(Tick tick)
    : tick_(std::move(tick))
{
}

LogWorker::~LogWorker()
{
    stop();
}

void LogWorker::start(int intervalMs)
{
    if (running_.load()) {
        return;
    }
    intervalMs_.store(intervalMs);
    running_.store(true);
    thread_ = std::thread([this] { run(); });
}

void LogWorker::stop()
{
    if (!running_.exchange(false)) {
        if (thread_.joinable()) {
            thread_.join();
        }
        return;
    }
    cv_.notify_all();
    if (thread_.joinable()) {
        thread_.join();
    }
}

void LogWorker::run()
{
    while (running_.load()) {
        if (tick_) {
            try {
                tick_();
            } catch (...) {
                // 后台线程里吞掉异常，避免 std::terminate
            }
        }
        std::unique_lock<std::mutex> lock(mutex_);
        cv_.wait_for(lock, std::chrono::milliseconds(intervalMs_.load()), [this] {
            return !running_.load();
        });
    }
}
