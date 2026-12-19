#pragma once

#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>

namespace qtlog {
namespace detail {

/// 稳定 ID 通道使用的小型异步分发器。
///
/// 与 spdlog 的全局线程池分开：每条日志由调用线程构造一份完整拥有的消息数据后
/// 入队，工作线程只负责把同一份 log_msg 一次性分发给源 logger 的全部 sink。
/// 这样父级 sink 不会重复入队/重复格式化，也便于按通道等待已接收消息排空。
class AsyncDispatchService {
public:
    AsyncDispatchService(int queueCapacity, int threadCount);
    ~AsyncDispatchService();

    AsyncDispatchService(const AsyncDispatchService &) = delete;
    AsyncDispatchService &operator=(const AsyncDispatchService &) = delete;

    /// 入队；队列满时阻塞等待（与 spdlog 的 block 溢出策略一致）。
    /// 停止后调用会直接在当前线程执行任务，保证已接收消息不丢。
    void post(std::function<void()> task);

    /// 停止接收，处理完队列中剩余任务后 join 所有工作线程（幂等）。
    void stop();

private:
    void workerLoop();

    std::mutex mutex_;
    // 生产者等待 notFull_（队列有空位），消费者等待 notEmpty_（有任务）。
    // 分开两个条件变量，避免 notify_one 唤醒到另一个条件不满足的等待者而丢失唤醒。
    std::condition_variable notEmpty_;
    std::condition_variable notFull_;
    std::deque<std::function<void()>> queue_;
    std::size_t capacity_;
    bool stopping_ = false;
    std::vector<std::thread> workers_;
};

} // namespace detail
} // namespace qtlog
