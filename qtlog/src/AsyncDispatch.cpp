#include "AsyncDispatch.h"

#include <algorithm>
#include <utility>

namespace qtlog {
namespace detail {

AsyncDispatchService::AsyncDispatchService(int queueCapacity, int threadCount)
    : capacity_(static_cast<std::size_t>(std::max(1, queueCapacity)))
{
    const int count = std::max(1, threadCount);
    workers_.reserve(static_cast<std::size_t>(count));
    for (int i = 0; i < count; ++i) {
        workers_.emplace_back([this]() { workerLoop(); });
    }
}

AsyncDispatchService::~AsyncDispatchService()
{
    stop();
}

void AsyncDispatchService::post(std::function<void()> task)
{
    if (!task) {
        return;
    }

    {
        std::unique_lock<std::mutex> lock(mutex_);
        notFull_.wait(lock, [this]() { return stopping_ || queue_.size() < capacity_; });
        if (stopping_) {
            lock.unlock();
            // 停止后不再有新的稳定通道日志；万一来不及失效，就在当前线程完成，不能丢。
            task();
            return;
        }
        queue_.push_back(std::move(task));
        notEmpty_.notify_one(); // 只负责唤醒消费者
    }
}

void AsyncDispatchService::stop()
{
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (stopping_) {
            return;
        }
        stopping_ = true;
    }
    // 停止时同时唤醒等待空位的生产者和等待任务的消费者；消费者会把队列排空。
    notEmpty_.notify_all();
    notFull_.notify_all();

    for (std::thread &worker : workers_) {
        if (worker.joinable()) {
            worker.join();
        }
    }
    workers_.clear();
}

void AsyncDispatchService::workerLoop()
{
    for (;;) {
        std::function<void()> task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            notEmpty_.wait(lock, [this]() { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                if (stopping_) {
                    return;
                }
                continue;
            }
            task = std::move(queue_.front());
            queue_.pop_front();
            notFull_.notify_one(); // 出队腾出空位，只唤醒生产者
        }
        try {
            task();
        } catch (...) {
            // 工作线程不能被单条日志的异常终止；任务自身负责收尾通知。
        }
    }
}

} // namespace detail
} // namespace qtlog
