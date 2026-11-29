# A shared library with a payload token of its own, used by a program that owns the sink: the cloned logger keeps its
# fields, and a logger or an error handler that the library makes for the sink does not.
#
# The library and the program each have their own copy of spdlog and jspdlog, on purpose: that is the setup of two
# modules with different tokens, which this test reproduces. Do not "fix" it by sharing one copy. Windows DLLs have
# their own copy anyway; on Linux and macOS the hidden visibility below gives the library its own.
#
# Every preset of this repository builds it. It is left out where the toolchain has no shared libraries, and on Unix
# where spdlog is an installed static library, which need not be position independent.
get_property(shared_libraries_supported GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS)
if(NOT shared_libraries_supported)
    message(STATUS "jspdlog: the cross-module test is left out, the toolchain has no shared libraries")
    return()
endif()
if(UNIX AND TARGET spdlog)
    get_target_property(spdlog_imported spdlog IMPORTED)
    get_target_property(spdlog_type spdlog TYPE)
    if(spdlog_imported AND spdlog_type STREQUAL "STATIC_LIBRARY")
        message(STATUS "jspdlog: the cross-module test is left out, the installed spdlog is a static library")
        return()
    endif()
endif()

add_library(jspdlog_test_shared SHARED library.cpp)
set_target_properties(jspdlog_test_shared PROPERTIES CXX_VISIBILITY_PRESET hidden VISIBILITY_INLINES_HIDDEN ON)
target_compile_definitions(jspdlog_test_shared PRIVATE JSPDLOG_TEST_BUILDING_MODULE)
target_link_libraries(jspdlog_test_shared PRIVATE jspdlog::jspdlog)
jspdlog_set_warnings(jspdlog_test_shared)

# A static spdlog, and {fmt} where it is a library of its own, go into the shared library, so they need position
# independent code.
foreach(dependency spdlog fmt)
    if(TARGET ${dependency})
        get_target_property(dependency_imported ${dependency} IMPORTED)
        if(NOT dependency_imported)
            set_target_properties(${dependency} PROPERTIES POSITION_INDEPENDENT_CODE ON)
        endif()
    endif()
endforeach()

add_executable(jspdlog_modules_test main.cpp)
target_link_libraries(jspdlog_modules_test PRIVATE jspdlog_test_shared jspdlog::jspdlog)
if(JSPDLOG_TEST_WITH_NLOHMANN)
    target_link_libraries(jspdlog_modules_test PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(jspdlog_modules_test PRIVATE JSPDLOG_TEST_NLOHMANN=1)
endif()
jspdlog_set_warnings(jspdlog_modules_test)

add_test(NAME modules COMMAND jspdlog_modules_test)
set_tests_properties(modules PROPERTIES TIMEOUT 30)
