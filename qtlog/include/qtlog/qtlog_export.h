#pragma once

// qtlog 的符号导出宏。
//
// 编译成动态库时（CMake: -DQTLOG_BUILD_SHARED=ON）：
//   构建 qtlog 自身时定义 QTLOG_BUILDING_LIBRARY → __declspec(dllexport)
//   使用者包含本头文件时（CMake 会带上 QTLOG_SHARED）→ __declspec(dllimport)
// 编译成静态库时不定义 QTLOG_SHARED，宏为空。

#if defined(_WIN32) || defined(__CYGWIN__)
#  if defined(QTLOG_SHARED)
#    if defined(QTLOG_BUILDING_LIBRARY)
#      define QTLOG_API __declspec(dllexport)
#    else
#      define QTLOG_API __declspec(dllimport)
#    endif
#  else
#    define QTLOG_API
#  endif
#else
#  define QTLOG_API __attribute__((visibility("default")))
#endif

// 导出的类里含有 STL 成员（pimpl / shared_ptr / QVector 等），这是常见做法，
// 关掉 MSVC 的 C4251 噪声（Qt、Poco 等库也同样处理）。
#if defined(_MSC_VER)
#  pragma warning(disable : 4251)
#endif
