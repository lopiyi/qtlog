#include "ConsoleSink.h"

#include <cstdio>
#include <string>

#include <QString>

#include <spdlog/pattern_formatter.h>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  include <windows.h>
#endif

namespace qtlog {
namespace detail {

namespace {

std::mutex g_consoleMutex;
bool g_consoleOwned = false; ///< 控制台是否由本进程 AllocConsole 创建

#ifdef _WIN32
WORD consoleColorFor(spdlog::level::level_enum level)
{
    constexpr WORD normal = FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE;
    switch (level) {
    case spdlog::level::trace:    return FOREGROUND_INTENSITY;
    case spdlog::level::debug:    return FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY;
    case spdlog::level::info:     return normal;
    case spdlog::level::warn:     return FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_INTENSITY;
    case spdlog::level::err:      return FOREGROUND_RED | FOREGROUND_INTENSITY;
    case spdlog::level::critical: return BACKGROUND_RED | FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE | FOREGROUND_INTENSITY;
    default:                      return normal;
    }
}
#endif

/// 控制台不可用时（例如 stdout 被重定向）直接写句柄：
/// 绕开 CRT 的文本模式转换，避免 spdlog 的 "\r\n" 被再次转义成空行
#ifdef _WIN32
void writeRedirected(HANDLE handle, const spdlog::memory_buf_t &buf)
{
    DWORD written = 0;
    ::WriteFile(handle, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr);
}
#else
void writeRedirected(const spdlog::memory_buf_t &buf)
{
    std::fwrite(buf.data(), 1, buf.size(), stdout);
    std::fflush(stdout);
}
#endif

} // namespace

ConsoleSink::ConsoleSink(bool colorize)
    : colorize_(colorize)
{
}

ConsoleSink::~ConsoleSink() = default;

void ConsoleSink::setEnabled(bool enabled)
{
    enabled_.store(enabled, std::memory_order_relaxed);
}

void ConsoleSink::setColorize(bool colorize)
{
    colorize_ = colorize;
}

bool ConsoleSink::attachConsole()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(g_consoleMutex);
    if (HWND window = ::GetConsoleWindow()) {
        // 进程本来就有控制台（命令行启动、VS 调试等）：只是确保它可见
        ::ShowWindow(window, SW_SHOW);
        return true;
    }

    // stdout 已经指向文件/管道（例如 app.exe > out.txt）：只创建控制台，不覆盖既有重定向
    HANDLE out = ::GetStdHandle(STD_OUTPUT_HANDLE);
    const bool alreadyRedirected =
        (out != nullptr && out != INVALID_HANDLE_VALUE && ::GetFileType(out) != FILE_TYPE_CHAR);

    if (!::AllocConsole()) {
        return false;
    }
    g_consoleOwned = true;
    ::SetConsoleTitleW(L"qtlog console");

    if (!alreadyRedirected) {
        // 让 printf / std::cout 也指向新控制台
        FILE *stream = nullptr;
        freopen_s(&stream, "CONOUT$", "w", stdout);
        freopen_s(&stream, "CONOUT$", "w", stderr);
        freopen_s(&stream, "CONIN$", "r", stdin);
    }
    return true;
#else
    return true;
#endif
}

void ConsoleSink::detachConsole()
{
#ifdef _WIN32
    std::lock_guard<std::mutex> lock(g_consoleMutex);
    if (!g_consoleOwned) {
        // 外部控制台不动，只停止输出
        return;
    }
    std::fflush(stdout);
    std::fflush(stderr);
    ::FreeConsole();
    g_consoleOwned = false;
#endif
}

bool ConsoleSink::isConsoleAttached()
{
#ifdef _WIN32
    return ::GetConsoleWindow() != nullptr;
#else
    return true;
#endif
}

void ConsoleSink::sink_it_(const spdlog::details::log_msg &msg)
{
    if (!enabled_.load(std::memory_order_relaxed)) {
        return;
    }

    spdlog::memory_buf_t buf;
    formatter_->format(msg, buf);

#ifdef _WIN32
    HANDLE handle = ::GetStdHandle(STD_OUTPUT_HANDLE);
    if (handle == nullptr || handle == INVALID_HANDLE_VALUE) {
        return;
    }
    if (::GetFileType(handle) != FILE_TYPE_CHAR) {
        writeRedirected(handle, buf); // 被重定向到文件/管道
        return;
    }

    CONSOLE_SCREEN_BUFFER_INFO info{};
    const WORD previous = ::GetConsoleScreenBufferInfo(handle, &info)
                              ? info.wAttributes
                              : static_cast<WORD>(FOREGROUND_RED | FOREGROUND_GREEN | FOREGROUND_BLUE);

    if (colorize_) {
        ::SetConsoleTextAttribute(handle, consoleColorFor(msg.level));
    }

    // 控制台按 UTF-16 输出，中文才不会乱码
    const std::wstring wide =
        QString::fromUtf8(buf.data(), static_cast<int>(buf.size())).toStdWString();
    DWORD written = 0;
    ::WriteConsoleW(handle, wide.c_str(), static_cast<DWORD>(wide.size()), &written, nullptr);

    if (colorize_) {
        ::SetConsoleTextAttribute(handle, previous);
    }
#else
    writeRedirected(buf);
#endif
}

void ConsoleSink::flush_()
{
    std::fflush(stdout);
}

} // namespace detail
} // namespace qtlog
