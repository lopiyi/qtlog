# 多 DLL 场景示例：一个 exe + 两个插件 DLL，三者都往同一套日志里写。
#
# 用 qtlog 的两种构建方式各跑一次，对比差异：
#   cmake -S . -B build-static -DQTLOG_BUILD_SHARED=OFF   # 静态库：每个模块各有一份 LogHub（问题）
#   cmake -S . -B build-shared -DQTLOG_BUILD_SHARED=ON    # 动态库：三者共享同一个 LogHub（正确）
#
# 结果文件：<log-dir>/multidll-result.txt 里的 registeredWindows 会直接暴露差异。

add_library(multidll_plugin_a SHARED plugin_a.cpp)
set_target_properties(multidll_plugin_a PROPERTIES
    AUTOMOC ON
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)
target_link_libraries(multidll_plugin_a PRIVATE qtlog::qtlog)

add_library(multidll_plugin_b SHARED plugin_b.cpp)
set_target_properties(multidll_plugin_b PROPERTIES
    AUTOMOC ON
    WINDOWS_EXPORT_ALL_SYMBOLS ON
)
target_link_libraries(multidll_plugin_b PRIVATE qtlog::qtlog)

add_executable(multidll_main WIN32 main.cpp)
target_link_libraries(multidll_main PRIVATE qtlog::qtlog multidll_plugin_a multidll_plugin_b)

# 动态库模式下，把 qtlog 的 DLL 拷到 exe 旁边
if(QTLOG_BUILD_SHARED AND WIN32)
    add_custom_command(TARGET multidll_main POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_FILE:qtlog> $<TARGET_FILE_DIR:multidll_main>
        COMMENT "复制 qtlog 运行时 DLL 到输出目录")
endif()

if(MSVC)
    foreach(_target multidll_plugin_a multidll_plugin_b multidll_main)
        target_compile_options(${_target} PRIVATE /W4 /permissive- /wd4724)
    endforeach()
endif()
