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
    return path.toStdString();
#endif
}

} // namespace detail
} // namespace qtlog
