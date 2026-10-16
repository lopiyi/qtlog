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

# 动态库模式下，把 qtlog 的 DLL 拷到 exe 旁边
if(QTLOG_BUILD_SHARED AND WIN32)
    add_custom_command(TARGET qtlog_demo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:qtlog> $<TARGET_FILE_DIR:qtlog_demo>
        COMMENT "复制 qtlog 运行时 DLL 到输出目录")
endif()

if(MSVC)
    # /wd4724：Qt 头文件（qhash.h）在 /W4 下产生的“潜在的以 0 求模”噪声
    target_compile_options(qtlog_demo PRIVATE /W4 /permissive- /wd4724)
endif()
