add_executable(qtlog_hierarchy_sample
    main.cpp
)

set_target_properties(qtlog_hierarchy_sample PROPERTIES
    AUTOMOC OFF
    AUTORCC OFF
    AUTOUIC OFF
)

target_link_libraries(qtlog_hierarchy_sample PRIVATE qtlog::qtlog)

if(MSVC)
    target_compile_options(qtlog_hierarchy_sample PRIVATE /W4 /permissive- /wd4724)
endif()
