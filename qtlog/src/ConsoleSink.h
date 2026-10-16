#pragma once

#include <atomic>
#include <mutex>

#include <spdlog/sinks/base_sink.h>

namespace qtlog {
namespace detail {

/// 常驻的控制台 sink。
///
/// 它的开关只改变自身状态，不去增删 logger 的 sink 列表，因此可以运行时随时切换，
/// 不存在“切换瞬间丢日志/竞态”的问题。
///
/// 在 Windows 上：GUI 程序默认没有控制台，attachConsole() 会动态 AllocConsole；
/// 若进程本来就有控制台（例如从命令行启动），则只做显示，不接管、不关闭它。
class ConsoleSink : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit ConsoleSink(bool colorize = true);
    ~ConsoleSink() override;

    void setEnabled(bool enabled);
    bool isEnabled() const { return enabled_.load(std::memory_order_relaxed); }

    void setColorize(bool colorize);

    /// 确保控制台可用；返回是否成功
    static bool attachConsole();
    /// 关闭由本进程创建的控制台（外部控制台不动）
    static void detachConsole();
    static bool isConsoleAttached();

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override;
    void flush_() override;

private:
    std::atomic<bool> enabled_{false};
    bool colorize_ = true;
};

} // namespace detail
} // namespace qtlog
