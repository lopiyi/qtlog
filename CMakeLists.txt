cmake_minimum_required(VERSION 3.21)

project(qtlog-demo
    VERSION 1.0.0
    DESCRIPTION "Qt6 + spdlog 多窗口日志系统（可复用库 qtlog + MDI 示例）"
    LANGUAGES CXX)

# 代码本身没有用到 C++20 特性，用 C++17 可以同时兼容 Qt 6 与 Qt 5.15。
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(MSVC)
    # 源码与日志文本都是 UTF-8
    add_compile_options(/utf-8)
endif()

# ---------------------------------------------------------------- spdlog 位置
# qtlog 优先使用 find_package 找到的 spdlog；找不到时用这里指定的源码目录一起编译。
# 换机器时用 -DQTLOG_SPDLOG_DIR=<spdlog 源码目录> 覆盖即可。
if(NOT QTLOG_SPDLOG_DIR)
    foreach(_cand
            "$ENV{SPDLOG_ROOT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/../spdlog-1.17.0"
            "${CMAKE_CURRENT_SOURCE_DIR}/third_party/spdlog")
        if(_cand AND EXISTS "${_cand}/include/spdlog/spdlog.h")
            set(QTLOG_SPDLOG_DIR "${_cand}" CACHE PATH "spdlog 源码目录" FORCE)
            break()
        endif()
    endforeach()
endif()

# Qt 版本选择放在顶层，让 qtlog、demo、samples 的 AUTOMOC 都能找到同一套 Qt。
# 构建 Qt5 版本时把 CMAKE_PREFIX_PATH 指向 Qt5 安装目录即可。
find_package(Qt6 QUIET COMPONENTS Widgets)
if(Qt6_FOUND)
    set(QTLOG_QT_VERSION_MAJOR 6)
else()
    find_package(Qt5 REQUIRED COMPONENTS Widgets)
    set(QTLOG_QT_VERSION_MAJOR 5)
endif()
message(STATUS "qtlog: 使用 Qt${QTLOG_QT_VERSION_MAJOR}")

add_subdirectory(qtlog)
add_subdirectory(demo)

option(QTLOG_BUILD_HIERARCHY_SAMPLE "构建多级日志挂载分层示例" ON)
if(QTLOG_BUILD_HIERARCHY_SAMPLE)
    add_subdirectory(samples/hierarchy)
endif()

# 自动化测试（QTest）；Qt 安装里没有 Test 组件时给出警告并跳过。
option(QTLOG_BUILD_TESTS "构建 qtlog 的 QTest 自动化测试" ON)
if(QTLOG_BUILD_TESTS)
    find_package(Qt${QTLOG_QT_VERSION_MAJOR} QUIET COMPONENTS Test)
    if(TARGET Qt${QTLOG_QT_VERSION_MAJOR}::Test)
        enable_testing()
        add_subdirectory(tests)
    else()
        message(WARNING "qtlog: 未找到 Qt Test 组件，跳过 tests/ 构建")
    endif()
endif()

# “多个 DLL 共用同一个日志库”的示例（也是验证静态/动态差异的实验台）
option(QTLOG_BUILD_MULTIDLL_SAMPLE "构建多 DLL 示例（exe + 2 个插件 DLL）" ON)
if(QTLOG_BUILD_MULTIDLL_SAMPLE)
    add_subdirectory(samples/multidll)
endif()
