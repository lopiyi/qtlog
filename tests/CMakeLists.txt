find_package(Qt${QTLOG_QT_VERSION_MAJOR} REQUIRED COMPONENTS Test)

add_executable(qtlog_multilevel_tests
    test_multilevel.cpp
)

set_target_properties(qtlog_multilevel_tests PROPERTIES
    AUTOMOC ON
    AUTORCC OFF
    AUTOUIC OFF
)

target_link_libraries(qtlog_multilevel_tests
    PRIVATE qtlog::qtlog Qt${QTLOG_QT_VERSION_MAJOR}::Test
)

if(MSVC)
    target_compile_options(qtlog_multilevel_tests PRIVATE /W4 /permissive- /wd4724)
endif()

if(WIN32)
    add_test(NAME qtlog_multilevel_tests
             COMMAND qtlog_multilevel_tests -platform offscreen)
    set_tests_properties(qtlog_multilevel_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
else()
    add_test(NAME qtlog_multilevel_tests
             COMMAND qtlog_multilevel_tests -platform offscreen)
    set_tests_properties(qtlog_multilevel_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endif()
