add_executable(qtlog_demo WIN32
    ChildWindow.cpp
    ChildWindow.h
    LogWorker.cpp
    LogWorker.h
    MainWindow.cpp
    MainWindow.h
    main.cpp
)

set_target_properties(qtlog_demo PROPERTIES
    AUTOMOC ON
    AUTORCC OFF
    AUTOUIC OFF
)

target_link_libraries(qtlog_demo PRIVATE qtlog::qtlog)

# 动态库模式下，把 qtlog 及其动态依赖（spdlog/fmt）的 DLL 拷到 exe 旁边。
# 只拷 $<TARGET_FILE:qtlog> 不够：qtlog.dll 还动态依赖 spdlog.dll/fmt.dll，
# 缺了它们双击 exe 会直接以 0xC0000135（找不到 DLL）启动失败。
# 但必须过滤掉 Qt6*.dll：把 Qt 的 DLL 拽到 exe 目录会和 PATH 上的 Qt 安装混用，
# 反而让程序启动即 fail-fast（0xC0000409）。Qt 的部署交给 PATH 或 windeployqt。
if(QTLOG_BUILD_SHARED AND WIN32)
    if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
        set(_qtlog_runtime_dlls
            "$<FILTER:$<TARGET_RUNTIME_DLLS:qtlog_demo>,INCLUDE,.*(qtlog|spdlog|fmt)d?\.dll>")
    else()
        set(_qtlog_runtime_dlls "$<TARGET_FILE:qtlog>")
    endif()
    add_custom_command(TARGET qtlog_demo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                ${_qtlog_runtime_dlls} $<TARGET_FILE_DIR:qtlog_demo>
        COMMAND_EXPAND_LISTS
        COMMENT "复制 qtlog/spdlog/fmt 运行时 DLL 到输出目录")
endif()

if(MSVC)
    # /wd4724：Qt 头文件（qhash.h）在 /W4 下产生的“潜在的以 0 求模”噪声
    target_compile_options(qtlog_demo PRIVATE /W4 /permissive- /wd4724)
endif()
