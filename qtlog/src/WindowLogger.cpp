#include "qtlog/WindowLogger.h"

#include <string>

#include <spdlog/details/os.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/sink.h>
#include <spdlog/spdlog.h>

#include "AsyncDispatch.h"
#include "ChannelHandle.h"
#include "LogLevelMap.h"

namespace qtlog {

namespace {

/// 稳定通道异步任务：完整拥有消息正文与源码位置字符串，
/// 避免队列中的 string_view 指向调用线程的临时数据。
struct AsyncLogTask {
    std::shared_ptr<detail::ChannelHandle> handle;
    std::shared_ptr<spdlog::logger> logger;
    std::string loggerName;
    std::string payload;
    std::string fileName;
    std::string functionName;
    spdlog::level::level_enum level = spdlog::level::info;
    spdlog::log_clock::time_point time;
    std::size_t threadId = 0;
    int line = 0;
};

void deliverAsyncTask(const std::shared_ptr<AsyncLogTask> &task)
{
    spdlog::details::log_msg msg;
    msg.logger_name = spdlog::string_view_t(task->loggerName.data(), task->loggerName.size());
    msg.level = task->level;
    msg.time = task->time;
    msg.thread_id = task->threadId;
    msg.source = spdlog::source_loc{
        task->fileName.empty() ? nullptr : task->fileName.c_str(),
        task->line,
        task->functionName.empty() ? nullptr : task->functionName.c_str()};
    msg.payload = spdlog::string_view_t(task->payload.data(), task->payload.size());

    try {
        // 只遍历源 logger 的 sink 列表一次：每个目标（本通道/祖先/ALL/控制台）各收到一次。
        // 父级 logger 不会被再次调用，因此不会重复入队或重复格式化。
        const auto &sinks = task->logger->sinks();
        for (const auto &sink : sinks) {
            // 异步转发绕过 logger::sink_it_，必须在这里等价执行 sink 级过滤：
            // 文件/视图/控制台各自的级别（fileLevel/viewLevel/consoleLevel）不能被绕过。
            if (sink && sink->should_log(msg.level)) {
                sink->log(msg);
            }
        }
        const auto flushLevel = task->logger->flush_level();
        if (flushLevel != spdlog::level::off && task->level >= flushLevel) {
            task->logger->flush();
        }
    } catch (...) {
        // 异步工作线程不能因单条日志异常退出；状态收尾由 AsyncLogTaskDeleter 保证。
    }
}

} // namespace

WindowLogger::WindowLogger(std::shared_ptr<detail::ChannelHandle> handle,
                           QString windowId,
                           bool isLocal)
    : handle_(std::move(handle))
    , windowId_(std::move(windowId))
    , local_(isLocal)
{
}

bool WindowLogger::isValid() const
{
    // 只读原子有效标记，避免与销毁线程重置 shared_ptr 产生数据竞争。
    return handle_ && handle_->alive.load(std::memory_order_acquire);
}

void WindowLogger::log(LogLevel level, const QString &message) const
{
    log(level, message, SourceLocation{});
}

void WindowLogger::log(LogLevel level, const QString &message, const SourceLocation &source) const
{
    const std::shared_ptr<detail::ChannelHandle> handle = handle_;
    if (!handle) {
        return;
    }

    // 与稳定通道销毁互斥：要么本条日志在销毁前完整进入写入流程，要么在失效后被忽略。
    std::lock_guard<std::mutex> lock(handle->writeMutex);
    if (!handle->alive.load(std::memory_order_acquire)) {
        return;
    }

    const std::shared_ptr<spdlog::logger> &target = local_ ? handle->local : handle->broadcast;
    if (!target) {
        return;
    }

    const auto spdLevel = detail::toSpdlog(level);
    if (!target->should_log(spdLevel)) {
        return;
    }

    const QByteArray utf8 = message.toUtf8();
    const spdlog::string_view_t payload(utf8.constData(), static_cast<std::size_t>(utf8.size()));

    if (handle->stable && handle->asyncService) {
        // 稳定通道的异步写入：消息在此刻完整拷贝，之后由分发器一次性投递给全部 sink。
        auto task = std::make_shared<AsyncLogTask>();
        task->handle = handle;
        task->logger = target;
        task->loggerName = target->name();
        task->payload.assign(utf8.constData(), static_cast<std::size_t>(utf8.size()));
        if (source.file) {
            task->fileName = source.file;
        }
        if (source.function) {
            task->functionName = source.function;
        }
        task->level = spdLevel;
        task->time = spdlog::log_clock::now();
        task->threadId = spdlog::details::os::thread_id();
        task->line = source.line;

        handle->addPending();
        try {
            handle->asyncService->post([task]() {
                deliverAsyncTask(task);
                task->handle->completePending();
            });
        } catch (...) {
            // 极端情况下入队失败：回滚计数，避免销毁等待永远不返回。
            handle->completePending();
        }
        return;
    }

    target->log(spdlog::source_loc{source.file, source.line, source.function}, spdLevel, payload);
}

WindowLogger WindowLogger::local() const
{
    const std::shared_ptr<detail::ChannelHandle> handle = handle_;
    if (!handle) {
        return WindowLogger();
    }
    std::lock_guard<std::mutex> lock(handle->writeMutex);
    if (!handle->alive.load(std::memory_order_acquire) || !handle->local) {
        return WindowLogger();
    }
    return WindowLogger(handle, windowId_, true);
}

void WindowLogger::setLevel(LogLevel level) const
{
    const std::shared_ptr<detail::ChannelHandle> handle = handle_;
    if (!handle) {
        return;
    }
    const auto spdLevel = detail::toSpdlog(level);
    std::lock_guard<std::mutex> lock(handle->writeMutex);
    if (!handle->alive.load(std::memory_order_acquire)) {
        return;
    }
    if (local_) {
        // 与旧行为一致：专属句柄只改专属 logger，普通句柄同时改广播+专属。
        if (handle->local) {
            handle->local->set_level(spdLevel);
        }
    } else if (handle->broadcast) {
        handle->broadcast->set_level(spdLevel);
        if (handle->local) {
            handle->local->set_level(spdLevel);
        }
    } else if (handle->local) {
        handle->local->set_level(spdLevel);
    }
}

void WindowLogger::flush() const
{
    const std::shared_ptr<detail::ChannelHandle> handle = handle_;
    if (!handle) {
        return;
    }
    std::lock_guard<std::mutex> lock(handle->writeMutex);
    if (!handle->alive.load(std::memory_order_acquire)) {
        return;
    }
    if (local_) {
        if (handle->local) {
            handle->local->flush();
        }
    } else {
        if (handle->broadcast) {
            handle->broadcast->flush();
        }
        if (handle->local && handle->local != handle->broadcast) {
            handle->local->flush();
        }
    }
}

} // namespace qtlog
