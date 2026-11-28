include(FetchContent)

# Declared here (rather than in the top-level CMakeLists) so the default
# tracks the current value of JSPDLOG_BUILD_TESTS even across reconfigures.
option(JSPDLOG_TEST_WITH_NLOHMANN "Build the tests that need nlohmann/json: interop and fuzz replay (fetches it)" ON)

find_package(Catch2 3 CONFIG QUIET)
if(NOT Catch2_FOUND)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.5.4
        GIT_SHALLOW TRUE
        ${JSPDLOG_FETCH_SYSTEM}
    )
    FetchContent_MakeAvailable(Catch2)
    list(APPEND CMAKE_MODULE_PATH ${catch2_SOURCE_DIR}/extras)
endif()

include(Catch)

if(JSPDLOG_TEST_WITH_NLOHMANN)
    find_package(nlohmann_json 3.10 CONFIG QUIET)
    if(NOT nlohmann_json_FOUND)
        FetchContent_Declare(
            nlohmann_json
            GIT_REPOSITORY https://github.com/nlohmann/json.git
            GIT_TAG v3.11.3
            GIT_SHALLOW TRUE
            ${JSPDLOG_FETCH_SYSTEM}
        )
        FetchContent_MakeAvailable(nlohmann_json)
    endif()
endif()

add_executable(
    jspdlog_tests
    test_formatter.cpp
    test_json_logger.cpp
    test_fields.cpp
    test_exceptions.cpp
    test_presets.cpp
    test_lazy.cpp
    test_macros.cpp
    test_active_level.cpp
    test_value_types.cpp
    test_utf8.cpp
    test_source_location.cpp
    test_spdlog_interop.cpp
    test_factories.cpp
    test_trace.cpp
)
target_link_libraries(jspdlog_tests PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain)
# One unit with another active level in the same executable, which checks that only the macros read the setting.
set_source_files_properties(test_active_level.cpp PROPERTIES COMPILE_DEFINITIONS JSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)
# Lets a test check that the header's version macros match project(VERSION).
target_compile_definitions(jspdlog_tests PRIVATE JSPDLOG_TEST_PROJECT_VERSION="${PROJECT_VERSION}")
# The formatter tests parse each line with nlohmann/json when it is available and skip those checks otherwise.
if(JSPDLOG_TEST_WITH_NLOHMANN)
    target_link_libraries(jspdlog_tests PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(jspdlog_tests PRIVATE JSPDLOG_TEST_NLOHMANN=1)
endif()
jspdlog_set_warnings(jspdlog_tests)

catch_discover_tests(jspdlog_tests)

# Defines its own JSPDLOG_ASSERT, so it is its own executable.
add_executable(jspdlog_assert_tests test_assert.cpp)
target_link_libraries(jspdlog_assert_tests PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain)
jspdlog_set_warnings(jspdlog_assert_tests)
catch_discover_tests(jspdlog_assert_tests)

# The error handler tests run under a short timeout: a handler that deadlocks must show up as a failure, not a hang.
add_executable(jspdlog_error_handler_tests test_error_handler.cpp)
target_link_libraries(jspdlog_error_handler_tests PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain)
if(JSPDLOG_TEST_WITH_NLOHMANN)
    target_link_libraries(jspdlog_error_handler_tests PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(jspdlog_error_handler_tests PRIVATE JSPDLOG_TEST_NLOHMANN=1)
endif()
jspdlog_set_warnings(jspdlog_error_handler_tests)
catch_discover_tests(jspdlog_error_handler_tests PROPERTIES TIMEOUT 10)

# The exception forms in a unit without RTTI. It has its own main, because Catch2 is built with RTTI. jspdlog::jspdlog
# is linked for the include paths and spdlog.
add_executable(jspdlog_nortti_tests test_exceptions_nortti.cpp)
target_link_libraries(jspdlog_nortti_tests PRIVATE jspdlog::jspdlog)
if(MSVC)
    target_compile_options(jspdlog_nortti_tests PRIVATE /GR-)
else()
    target_compile_options(jspdlog_nortti_tests PRIVATE -fno-rtti)
endif()
if(JSPDLOG_TEST_WITH_NLOHMANN)
    target_link_libraries(jspdlog_nortti_tests PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(jspdlog_nortti_tests PRIVATE JSPDLOG_TEST_NLOHMANN=1)
endif()
jspdlog_set_warnings(jspdlog_nortti_tests)
add_test(NAME exceptions_nortti COMMAND jspdlog_nortti_tests)

# test_utf8.cpp again, once per other UTF-8 policy and once with line separator escaping. These targets do not link
# jspdlog::jspdlog, whose interface definitions would clash with the policy defined here.
function(jspdlog_add_utf8_variant name)
    cmake_parse_arguments(ARG "" "POLICY;SEPARATORS" "" ${ARGN})
    add_executable(${name} test_utf8.cpp)
    target_include_directories(${name} PRIVATE ${PROJECT_SOURCE_DIR}/include)
    target_compile_features(${name} PRIVATE cxx_std_17)
    target_link_libraries(${name} PRIVATE spdlog::spdlog Catch2::Catch2WithMain)
    target_compile_definitions(${name} PRIVATE JSPDLOG_UTF8_POLICY=JSPDLOG_UTF8_${ARG_POLICY})
    if(ARG_SEPARATORS)
        target_compile_definitions(${name} PRIVATE JSPDLOG_ESCAPE_LINE_SEPARATORS=1)
    endif()
    if(JSPDLOG_TEST_WITH_NLOHMANN)
        target_link_libraries(${name} PRIVATE nlohmann_json::nlohmann_json)
        target_compile_definitions(${name} PRIVATE JSPDLOG_TEST_NLOHMANN=1)
    endif()
    jspdlog_set_warnings(${name})
    catch_discover_tests(${name} TEST_PREFIX "${name}: ")
endfunction()

jspdlog_add_utf8_variant(jspdlog_utf8_escape_tests POLICY ESCAPE)
jspdlog_add_utf8_variant(jspdlog_utf8_pass_tests POLICY PASS)
jspdlog_add_utf8_variant(jspdlog_utf8_separator_tests POLICY REPLACE SEPARATORS ON)
jspdlog_add_utf8_variant(jspdlog_utf8_pass_separator_tests POLICY PASS SEPARATORS ON)

# fork after a module that logged was unloaded with dlclose, which the cached process id must survive.
if(UNIX)
    add_library(jspdlog_test_module MODULE dlclose_fork/module.cpp)
    target_link_libraries(jspdlog_test_module PRIVATE jspdlog::jspdlog)
    jspdlog_set_warnings(jspdlog_test_module)
    # The test needs the module gone after dlclose. A static spdlog, and {fmt} where it is a library of its own, go into
    # the module, so they need position independent code, and GCC's unique symbols in any of them would keep it loaded.
    foreach(dependency jspdlog_test_module spdlog fmt)
        if(TARGET ${dependency})
            get_target_property(dependency_imported ${dependency} IMPORTED)
            if(NOT dependency_imported)
                set_target_properties(${dependency} PROPERTIES POSITION_INDEPENDENT_CODE ON)
                if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
                    target_compile_options(${dependency} PRIVATE -fno-gnu-unique)
                endif()
            endif()
        endif()
    endforeach()
    add_executable(jspdlog_dlclose_fork_test dlclose_fork/main.cpp)
    target_link_libraries(jspdlog_dlclose_fork_test PRIVATE ${CMAKE_DL_LIBS})
    jspdlog_set_warnings(jspdlog_dlclose_fork_test)
    target_compile_definitions(
        jspdlog_dlclose_fork_test
        PRIVATE JSPDLOG_TEST_MODULE_PATH="$<TARGET_FILE:jspdlog_test_module>"
    )
    add_dependencies(jspdlog_dlclose_fork_test jspdlog_test_module)
    add_test(NAME dlclose_fork COMMAND jspdlog_dlclose_fork_test)
    # 77: the C library kept the module loaded, so there was nothing to test.
    set_tests_properties(dlclose_fork PROPERTIES TIMEOUT 10 SKIP_RETURN_CODE 77)
endif()

# Code that must not compile: each file is a target excluded from the build, and the test builds it and expects failure.
# A control target builds the same file with the offending line replaced by a valid one and must succeed, so a failure
# for an unrelated reason (a broken include, a typo) cannot pass as the expected one. The tests build in the shared
# build directory, so they hold a lock and never run in parallel.
# A key that needs escaping, and a format string that is only known at run time, are compile errors only where the
# header and {fmt} use consteval, which they do when the compiler defines __cpp_consteval. Ask the compiler with the
# flags of this build rather than assume it from the standard.
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_FLAGS "${CMAKE_CXX${CMAKE_CXX_STANDARD}_STANDARD_COMPILE_OPTION}")
check_cxx_source_compiles(
    "#ifndef __cpp_consteval
#error no consteval
#endif
int main() { return 0; }"
    JSPDLOG_TEST_HAS_CONSTEVAL
)
unset(CMAKE_REQUIRED_FLAGS)
set(JSPDLOG_COMPILE_FAIL_EXTRA)
if(JSPDLOG_TEST_HAS_CONSTEVAL)
    list(APPEND JSPDLOG_COMPILE_FAIL_EXTRA key_escape runtime_string_with_args)
endif()
foreach(
    case
    ${JSPDLOG_COMPILE_FAIL_EXTRA}
    key_buffer
    info_int
    message_from_int_pair
    info_vector
    odd_fields
    fields_int
    value_pointer
    value_wchar
    value_unknown
    value_path_like
    value_steady_clock
    value_implicit_bool
    too_many_fields
    with_lazy
    fields_lazy
    lazy_as_message
    lazy_returns_callable
    lazy_mutable
    removed_call_typechecked
    utf8_policy_name
)
    foreach(kind fail control)
        add_executable(compile_${kind}_${case} EXCLUDE_FROM_ALL compile_fail/${case}.cpp)
        target_link_libraries(compile_${kind}_${case} PRIVATE jspdlog::jspdlog)
        add_test(
            NAME compile_${kind}.${case}
            COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target compile_${kind}_${case} --config $<CONFIG>
        )
        set_tests_properties(compile_${kind}.${case} PROPERTIES RESOURCE_LOCK jspdlog_build_dir)
    endforeach()
    target_compile_definitions(compile_control_${case} PRIVATE JSPDLOG_COMPILE_FAIL_CONTROL)
    jspdlog_set_warnings(compile_control_${case})
    set_tests_properties(compile_fail.${case} PROPERTIES WILL_FAIL TRUE)
endforeach()

# Translation units with different text settings must not link, which the linker of MSVC checks, also under clang-cl.
# As above, a control target with the same settings in both units must link. These targets do not link jspdlog::jspdlog,
# whose interface definitions would clash with the settings defined here.
function(jspdlog_add_link_check case setting fail_value control_value)
    foreach(kind fail control)
        set(target link_${kind}_${case})
        add_library(${target}_other OBJECT EXCLUDE_FROM_ALL link_fail/other.cpp)
        add_executable(${target} EXCLUDE_FROM_ALL link_fail/main.cpp $<TARGET_OBJECTS:${target}_other>)
        foreach(part ${target} ${target}_other)
            target_include_directories(${part} PRIVATE ${PROJECT_SOURCE_DIR}/include)
            target_compile_features(${part} PRIVATE cxx_std_17)
            target_link_libraries(${part} PRIVATE spdlog::spdlog)
        endforeach()
        target_compile_definitions(${target}_other PRIVATE ${setting}=${${kind}_value})
        add_test(
            NAME link_${kind}.${case}
            COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target ${target} --config $<CONFIG>
        )
        set_tests_properties(link_${kind}.${case} PROPERTIES RESOURCE_LOCK jspdlog_build_dir)
    endforeach()
    # The linker's report of a mismatch, so a build that fails for another reason does not pass.
    set_tests_properties(link_fail.${case} PROPERTIES PASS_REGULAR_EXPRESSION "LNK2038")
endfunction()

if(MSVC)
    jspdlog_add_link_check(utf8_policy JSPDLOG_UTF8_POLICY JSPDLOG_UTF8_ESCAPE JSPDLOG_UTF8_REPLACE)
    jspdlog_add_link_check(line_separators JSPDLOG_ESCAPE_LINE_SEPARATORS 1 0)
endif()

if(JSPDLOG_TEST_WITH_NLOHMANN)
    # nlohmann.cpp only includes jspdlog/nlohmann.h, so the header is also compiled on its own.
    add_executable(jspdlog_nlohmann_interop_test test_nlohmann_interop.cpp nlohmann.cpp)
    target_link_libraries(
        jspdlog_nlohmann_interop_test
        PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain nlohmann_json::nlohmann_json
    )
    jspdlog_set_warnings(jspdlog_nlohmann_interop_test)
    catch_discover_tests(jspdlog_nlohmann_interop_test)
endif()

# install_smoke is a separate standalone project (see install_smoke/CMakeLists.txt)
# that has to find_package() jspdlog from an installed tree. It is driven from
# CI as a top-level configure, not added as a subdirectory here, because the
# find_package would otherwise fail before jspdlog is installed.

# Fuzz targets, replayed as ordinary tests. They parse every line with nlohmann/json.
if(JSPDLOG_TEST_WITH_NLOHMANN)
    add_subdirectory(fuzz)
endif()
