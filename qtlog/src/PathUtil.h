#pragma once

#include <QString>

#include <spdlog/common.h>

namespace qtlog {
namespace detail {

/// QString → spdlog 的文件名类型
/// （若构建时给 spdlog 定义了 SPDLOG_WCHAR_FILENAMES，则是 std::wstring，可支持中文目录）
inline spdlog::filename_t toSpdlogPath(const QString &path)
{
#ifdef SPDLOG_WCHAR_FILENAMES
    return path.toStdWString();
#else
#  ifdef _WIN32
    // spdlog 的窄路径最终走 fopen，使用系统 ANSI 代码页。
    // 直接给 UTF-8 字节会在中文 Windows 上创建乱码文件名（例如“相机1”变“鐩告満1”）。
    return path.toLocal8Bit().toStdString();
#  else
    return path.toStdString();
#  endif
#endif
}

} // namespace detail
} // namespace qtlog
