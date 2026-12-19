cmake_minimum_required(VERSION 3.21)

# qtlog 既可作为本仓库的子目录，也可被别的项目 add_subdirectory 引入。
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    project(qtlog VERSION 1.0.0 LANGUAGES CXX)
endif()

option(QTLOG_INSTALL "生成 qtlog 的 install/export 规则（需要系统已安装的 spdlog）" OFF)
option(QTLOG_BUILD_SHARED "把 qtlog 编译成动态库（qtlogd.dll）——多个 DLL/EXE 共享同一个 LogHub 时必须开启" OFF)

# 作为独立项目构建时自己查找 Qt；作为子目录时用顶层已选好的版本。
# Qt 6 和 Qt 5.15 都能构建：优先 Qt6，找不到时退回 Qt5。
if(NOT DEFINED QTLOG_QT_VERSION_MAJOR)
    find_package(Qt6 QUIET COMPONENTS Widgets)
    if(Qt6_FOUND)
        set(QTLOG_QT_VERSION_MAJOR 6)
    else()
        find_package(Qt5 REQUIRED COMPONENTS Widgets)
        set(QTLOG_QT_VERSION_MAJOR 5)
    endif()
endif()
message(STATUS "qtlog: 使用 Qt${QTLOG_QT_VERSION_MAJOR}")

# ------------------------------------------------------------------ spdlog
set(QTLOG_SPDLOG_FROM_SOURCE FALSE)
find_package(spdlog QUIET CONFIG)
if(spdlog_FOUND)
    message(STATUS "qtlog: 使用已安装的 spdlog ${spdlog_VERSION}")
elseif(QTLOG_SPDLOG_DIR AND EXISTS "${QTLOG_SPDLOG_DIR}/include/spdlog/spdlog.h")
    message(STATUS "qtlog: 使用 spdlog 源码 ${QTLOG_SPDLOG_DIR}")
    set(SPDLOG_BUILD_SHARED OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_EXAMPLE OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_EXAMPLE_HO OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_TESTS_HO OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_BENCH OFF CACHE BOOL "" FORCE)
    set(SPDLOG_BUILD_WARNINGS OFF CACHE BOOL "" FORCE)
    set(SPDLOG_INSTALL OFF CACHE BOOL "" FORCE)
    set(SPDLOG_SYSTEM_INCLUDES ON CACHE BOOL "" FORCE)
    add_subdirectory("${QTLOG_SPDLOG_DIR}" "${CMAKE_CURRENT_BINARY_DIR}/_spdlog" EXCLUDE_FROM_ALL)
    if(WIN32)
        # 让 spdlog 的 file sink 接受宽字符路径，日志目录含中文也能用
        target_compile_definitions(spdlog PUBLIC SPDLOG_WCHAR_FILENAMES)
    endif()
    set(QTLOG_SPDLOG_FROM_SOURCE TRUE)
else()
    message(FATAL_ERROR
        "qtlog 需要 spdlog。二者任选其一：\n"
        "  1) 安装 spdlog，使 find_package(spdlog CONFIG) 能找到；\n"
        "  2) 用 -DQTLOG_SPDLOG_DIR=<spdlog 源码目录> 指定源码位置。")
endif()

# ------------------------------------------------------------------ 库目标
if(QTLOG_BUILD_SHARED)
    set(_qtlog_library_type SHARED)
    message(STATUS "qtlog: 编译为动态库（多模块共享同一个 LogHub）")
else()
    set(_qtlog_library_type STATIC)
    message(STATUS "qtlog: 编译为静态库（单模块使用；多个 DLL/EXE 请用 -DQTLOG_BUILD_SHARED=ON）")
endif()

add_library(qtlog ${_qtlog_library_type}
    include/qtlog/LogConfig.h
    include/qtlog/LogHub.h
    include/qtlog/ILogView.h
    include/qtlog/LogLevel.h
    include/qtlog/LogMessage.h
    include/qtlog/LoggerOptions.h
    include/qtlog/SourceLocation.h
    include/qtlog/Testing.h
    include/qtlog/LogWindow.h
    include/qtlog/WindowLogger.h
    include/qtlog/qtlog.h
    include/qtlog/qtlog_export.h
    src/AsyncDispatch.cpp
    src/AsyncDispatch.h
    src/ChannelHandle.h
    src/ConsoleSink.cpp
    src/ConsoleSink.h
    src/DisplayNameMap.h
    src/ILogView.cpp
    src/LogHub.cpp
    src/LogClock.cpp
    src/LogClock.h
    src/LogLevelMap.h
    src/LogWindow.cpp
    src/PathUtil.h
    src/QtLogSink.cpp
    src/QtLogSink.h
    src/RollingFileSink.cpp
    src/RollingFileSink.h
    src/WindowLogger.cpp
)
add_library(qtlog::qtlog ALIAS qtlog)

set_target_properties(qtlog PROPERTIES
    AUTOMOC ON
    AUTORCC OFF
    AUTOUIC OFF
    POSITION_INDEPENDENT_CODE ON
    # Debug 版本生成 qtlogd.lib，与 MSVC/spdlog(Qt) 的命名习惯一致
    DEBUG_POSTFIX "d"
)

target_include_directories(qtlog PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<INSTALL_INTERFACE:include>
)

# Qt 是公开依赖；spdlog 只在本库内部使用，使用者不需要 include / 链接它
target_link_libraries(qtlog
    PUBLIC Qt${QTLOG_QT_VERSION_MAJOR}::Widgets
    PRIVATE spdlog::spdlog
)

# 动态库：构建自身时 dllexport，使用者自动 dllexport→dllimport
target_compile_definitions(qtlog PRIVATE QTLOG_BUILDING_LIBRARY)
if(QTLOG_BUILD_SHARED)
    target_compile_definitions(qtlog PUBLIC QTLOG_SHARED)
endif()

if(MSVC)
    # /wd4724：Qt 头文件（qhash.h）在 /W4 下产生的“潜在的以 0 求模”噪声
    target_compile_options(qtlog PRIVATE /W4 /permissive- /wd4724)
endif()

# ------------------------------------------------------------------ install
if(QTLOG_INSTALL)
    if(QTLOG_SPDLOG_FROM_SOURCE)
        message(FATAL_ERROR
            "QTLOG_INSTALL=ON 时 spdlog 必须来自 find_package（已安装），"
            "不能来自源码目录，否则导出的目标无法被下游项目解析。")
    endif()

    include(CMakePackageConfigHelpers)
    include(GNUInstallDirs)

    install(TARGETS qtlog
        EXPORT qtlogTargets
        ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
        LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}   # DLL 装到 bin
    )
    install(DIRECTORY include/ DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
    install(EXPORT qtlogTargets
        NAMESPACE qtlog::
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qtlog
    )

    configure_package_config_file(
        cmake/qtlogConfig.cmake.in
        "${CMAKE_CURRENT_BINARY_DIR}/qtlogConfig.cmake"
        INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qtlog
    )
    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/qtlogConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        "${CMAKE_CURRENT_BINARY_DIR}/qtlogConfig.cmake"
        "${CMAKE_CURRENT_BINARY_DIR}/qtlogConfigVersion.cmake"
        DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/qtlog
    )
endif()
