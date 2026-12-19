#pragma once

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>

namespace spdlog { class logger; }

namespace qtlog {
namespace detail {

class AsyncDispatchService;

/// WindowLogger 句柄与 LogHub 通道之间的共享状态。
///
/// 稳定 ID 通道销毁时，LogHub 在 writeMutex 保护下把 alive 置为 false，
/// 并等待所有已接收的异步任务完成，然后释放 broadcast/local。
/// 仍在调用方手里的旧 WindowLogger 副本只能看到 alive == false，不能再写文件或新通道。
/// 旧数字通道（legacy）保持兼容：销毁后 alive 一直为 true，旧副本仍可写自己的旧文件。
struct ChannelHandle {
    std::mutex writeMutex;          ///< 串行化写入 + 销毁/清空 loggers
    std::atomic<bool> alive{true};  ///< 失效标记（稳定通道销毁/无效后为 false）
    bool stable = false;            ///< 是否稳定 ID 通道（严格生命周期）
    std::shared_ptr<AsyncDispatchService> asyncService; ///< 稳定通道的异步分发器（nullptr = 同步）
    std::shared_ptr<spdlog::logger> broadcast;
    std::shared_ptr<spdlog::logger> local;

    std::mutex drainMutex;
    std::condition_variable drainCv;
    int pending = 0; ///< 已接收、尚未处理完的异步消息条数

    void addPending()
    {
        std::lock_guard<std::mutex> lock(drainMutex);
        ++pending;
    }

    void completePending()
    {
        {
            std::lock_guard<std::mutex> lock(drainMutex);
            if (pending > 0) {
                --pending;
            }
        }
        drainCv.notify_all();
    }

    void waitDrained()
    {
        std::unique_lock<std::mutex> lock(drainMutex);
        drainCv.wait(lock, [this]() { return pending == 0; });
    }
};

} // namespace detail
} // namespace qtlog
