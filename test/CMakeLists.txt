include(FetchContent)

option(JSPDLOG_TEST_WITH_NLOHMANN "Build the tests that need nlohmann/json: interop and fuzz replay (fetches it)" ON)
option(JSPDLOG_TEST_WITH_RAPIDJSON "Build the tests of jspdlog/rapidjson.h (fetches RapidJSON)" ON)
# Off by default: Boost is a large download when it is not installed, and glaze needs a C++23 compiler.
option(JSPDLOG_TEST_WITH_BOOST_JSON "Build the tests of jspdlog/boost_json.h (finds Boost, or fetches it)" OFF)
option(JSPDLOG_TEST_WITH_GLAZE "Build the tests of jspdlog/glaze.h (fetches glaze, needs C++23)" OFF)

find_package(Catch2 3 CONFIG QUIET)
if(NOT Catch2_FOUND)
    FetchContent_Declare(
        Catch2
        GIT_REPOSITORY https://github.com/catchorg/Catch2.git
        GIT_TAG v3.16.1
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
            GIT_TAG v3.12.0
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
    test_duplicate_keys.cpp
    test_exceptions.cpp
    test_presets.cpp
    presets.cpp
    test_lazy.cpp
    test_macros.cpp
    macros.cpp
    test_active_level.cpp
    test_value_types.cpp
    test_utf8.cpp
    test_source_location.cpp
    test_spdlog_interop.cpp
    test_factories.cpp
    test_trace.cpp
    trace.cpp
    test_testing.cpp
)
target_link_libraries(jspdlog_tests PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain)
if(WIN32)
    # The headers after <windows.h> without NOMINMAX, whose min and max macros they must survive.
    target_sources(jspdlog_tests PRIVATE windows_h.cpp)
endif()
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

# Ends the program, so it is its own executable.
add_executable(jspdlog_terminate_test terminate_on_duplicate_key.cpp)
target_link_libraries(jspdlog_terminate_test PRIVATE jspdlog::jspdlog)
jspdlog_set_warnings(jspdlog_terminate_test)
add_test(NAME terminate_on_duplicate_key COMMAND jspdlog_terminate_test)
set_tests_properties(
    terminate_on_duplicate_key
    PROPERTIES
        PASS_REGULAR_EXPRESSION
            "the key \"id\" appears twice in a line of logger \"orders\", logged at shop.cpp:7 \\(pay\\)"
)

# The error handler tests run under a short timeout: a handler that deadlocks must show up as a failure, not a hang.
add_executable(jspdlog_error_handler_tests test_error_handler.cpp error_handler.cpp)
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

# A json_logger handed to a shared library with a payload token of its own.
add_subdirectory(modules)

# Code that must not compile: each file is a target excluded from the build, and the test builds it and expects failure.
# A control target builds the same file with the offending line replaced by a valid one and must succeed, so a failure
# for an unrelated reason (a broken include, a typo) cannot pass as the expected one. The tests build in the shared
# build directory, so they hold a lock and never run in parallel.
# A format string that is only known at run time is a compile error only where the header and {fmt} use consteval,
# which they do when the compiler defines __cpp_consteval. Ask the compiler with the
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
    list(APPEND JSPDLOG_COMPILE_FAIL_EXTRA runtime_string_with_args unused_argument unused_second_argument)
endif()
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # Only Clang has the attribute that finds it.
    list(APPEND JSPDLOG_COMPILE_FAIL_EXTRA call_fields_variable)
endif()
if(JSPDLOG_TEST_WITH_NLOHMANN)
    list(APPEND JSPDLOG_COMPILE_FAIL_EXTRA nlohmann_without_header)
endif()
# The text a case must print, as a regular expression. A case without one passes on any compile error, because the
# compilers word the failure of overload resolution differently. Every text starts as its message starts, with
# "jspdlog: " or "fields: ", so the echo of a source line, which GCC and Clang print, cannot match it. The loop below
# checks that the source of a case does not contain its own text.
set(JSPDLOG_COMPILE_FAIL_EXPECT_value_pointer "jspdlog: pointers are rejected")
set(JSPDLOG_COMPILE_FAIL_EXPECT_value_wchar "jspdlog: wchar_t, char8_t")
set(JSPDLOG_COMPILE_FAIL_EXPECT_value_steady_clock "jspdlog: only system_clock time points")
set(JSPDLOG_COMPILE_FAIL_EXPECT_value_unknown "jspdlog: no JSON form for this type")
set(JSPDLOG_COMPILE_FAIL_EXPECT_value_implicit_bool "jspdlog: no JSON form for this type")
set(JSPDLOG_COMPILE_FAIL_EXPECT_odd_fields "fields: expected key/value pairs")
set(JSPDLOG_COMPILE_FAIL_EXPECT_too_many_fields "jspdlog: a braced list holds at most 16 fields")
set(JSPDLOG_COMPILE_FAIL_EXPECT_with_lazy "jspdlog: a callable value is lazy")
set(JSPDLOG_COMPILE_FAIL_EXPECT_fields_lazy "jspdlog: a callable value is lazy")
set(JSPDLOG_COMPILE_FAIL_EXPECT_lazy_mutable "jspdlog: a lazy value is called as const")
set(JSPDLOG_COMPILE_FAIL_EXPECT_lazy_returns_callable "jspdlog: a lazy value must return a value")
set(JSPDLOG_COMPILE_FAIL_EXPECT_nlohmann_without_header "jspdlog: include <jspdlog/nlohmann\\.h>")
set(JSPDLOG_COMPILE_FAIL_EXPECT_unused_argument "format_string_has_fewer_fields_than_arguments")
set(JSPDLOG_COMPILE_FAIL_EXPECT_unused_second_argument "format_string_has_fewer_fields_than_arguments")
# The word that GCC, Clang and MSVC all use for a call of a deleted function. An ambiguous call must not pass.
set(JSPDLOG_COMPILE_FAIL_EXPECT_single_string "deleted")
set(JSPDLOG_COMPILE_FAIL_EXPECT_single_string_with_message "deleted")
set(JSPDLOG_COMPILE_FAIL_EXPECT_exception_single_string "deleted")
set(JSPDLOG_COMPILE_FAIL_EXPECT_call_fields_variable "will be destroyed at the end of the full-expression")
# Built without exceptions, the failure must be the #error at the top of the header, not one from inside spdlog.
set(JSPDLOG_COMPILE_FAIL_EXPECT_no_exceptions "jspdlog needs C\\+\\+ exceptions")

foreach(
    case
    ${JSPDLOG_COMPILE_FAIL_EXTRA}
    info_int
    message_from_int_pair
    info_vector
    odd_fields
    single_string
    single_string_with_message
    exception_single_string
    wrap_one_argument
    fields_int
    value_pointer
    value_wchar
    value_unknown
    value_steady_clock
    value_implicit_bool
    too_many_fields
    with_lazy
    fields_lazy
    lazy_as_message
    lazy_returns_callable
    lazy_mutable
    removed_call_typechecked
    removed_call_derived
    no_exceptions
)
    foreach(kind fail control)
        add_executable(compile_${kind}_${case} EXCLUDE_FROM_ALL compile_fail/${case}.cpp)
        target_link_libraries(compile_${kind}_${case} PRIVATE jspdlog::jspdlog)
        if(case STREQUAL nlohmann_without_header)
            target_link_libraries(compile_${kind}_${case} PRIVATE nlohmann_json::nlohmann_json)
        endif()
        add_test(
            NAME compile_${kind}.${case}
            COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target compile_${kind}_${case} --config $<CONFIG>
        )
        set_tests_properties(compile_${kind}.${case} PROPERTIES RESOURCE_LOCK jspdlog_build_dir)
    endforeach()
    target_compile_definitions(compile_control_${case} PRIVATE JSPDLOG_COMPILE_FAIL_CONTROL)
    jspdlog_set_warnings(compile_control_${case})
    # PASS_REGULAR_EXPRESSION makes CTest ignore the exit code. A case that builds by mistake prints none of the text,
    # so it still fails.
    if(DEFINED JSPDLOG_COMPILE_FAIL_EXPECT_${case})
        file(READ compile_fail/${case}.cpp case_source)
        if(case_source MATCHES "${JSPDLOG_COMPILE_FAIL_EXPECT_${case}}")
            message(FATAL_ERROR "compile_fail/${case}.cpp contains the text its error must print")
        endif()
        set_tests_properties(
            compile_fail.${case}
            PROPERTIES WILL_FAIL FALSE PASS_REGULAR_EXPRESSION "${JSPDLOG_COMPILE_FAIL_EXPECT_${case}}"
        )
    else()
        set_tests_properties(compile_fail.${case} PROPERTIES WILL_FAIL TRUE)
    endif()
endforeach()
if(MSVC)
    target_compile_options(compile_fail_no_exceptions PRIVATE /EHs-c-)
else()
    target_compile_options(compile_fail_no_exceptions PRIVATE -fno-exceptions)
endif()
if(TARGET compile_fail_call_fields_variable)
    target_compile_options(compile_fail_call_fields_variable PRIVATE -Werror=dangling)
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

# The other JSON library headers, each in its own executable with a unit that includes only the header.
# Files extracted from a downloaded archive get the time of the extraction, so a new archive rebuilds what uses them.
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW)
endif()
if(JSPDLOG_TEST_WITH_RAPIDJSON)
    find_package(RapidJSON CONFIG QUIET)
    add_library(jspdlog_test_rapidjson INTERFACE)
    if(TARGET rapidjson)
        target_link_libraries(jspdlog_test_rapidjson INTERFACE rapidjson)
    elseif(RapidJSON_FOUND)
        target_include_directories(jspdlog_test_rapidjson SYSTEM INTERFACE ${RAPIDJSON_INCLUDE_DIRS})
    else()
        # The last release, 1.1.0, is from 2016 and warns on current compilers, so a commit of master is fetched. Its
        # CMakeLists.txt builds tests and documentation; the headers are all that is needed, so it is not added.
        FetchContent_Declare(
            rapidjson
            URL https://github.com/Tencent/rapidjson/archive/297637bc0a0f00dc504dbc1a47ebdaa577f8ae19.tar.gz
            URL_HASH SHA256=104f57d1512da80740a3eca7d7b2acee7f749d79dbf15328ad1869c5c962011b
            SOURCE_SUBDIR no-cmake
        )
        FetchContent_MakeAvailable(rapidjson)
        target_include_directories(jspdlog_test_rapidjson SYSTEM INTERFACE ${rapidjson_SOURCE_DIR}/include)
    endif()
    add_executable(jspdlog_rapidjson_interop_test test_rapidjson_interop.cpp rapidjson.cpp)
    target_link_libraries(
        jspdlog_rapidjson_interop_test
        PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain jspdlog_test_rapidjson
    )
    jspdlog_set_warnings(jspdlog_rapidjson_interop_test)
    catch_discover_tests(jspdlog_rapidjson_interop_test)
endif()

if(JSPDLOG_TEST_WITH_BOOST_JSON)
    find_package(Boost 1.75 CONFIG QUIET COMPONENTS json)
    if(NOT TARGET Boost::json)
        # The release archive for CMake, of which only Boost.JSON and the libraries it needs are configured.
        set(BOOST_INCLUDE_LIBRARIES json)
        set(BOOST_ENABLE_CMAKE ON)
        FetchContent_Declare(
            Boost
            URL https://github.com/boostorg/boost/releases/download/boost-1.92.0/boost-1.92.0-cmake.tar.xz
            URL_HASH SHA256=9bed76128d4e46755dbe818487788c6fceb6f72b378f4daa49b7e1e600d9088d
            ${JSPDLOG_FETCH_SYSTEM}
        )
        FetchContent_MakeAvailable(Boost)
    endif()
    add_executable(jspdlog_boost_json_interop_test test_boost_json_interop.cpp boost_json.cpp)
    target_link_libraries(jspdlog_boost_json_interop_test PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain Boost::json)
    jspdlog_set_warnings(jspdlog_boost_json_interop_test)
    catch_discover_tests(jspdlog_boost_json_interop_test)
endif()

if(JSPDLOG_TEST_WITH_GLAZE)
    find_package(glaze CONFIG QUIET)
    add_library(jspdlog_test_glaze INTERFACE)
    if(TARGET glaze::glaze)
        target_link_libraries(jspdlog_test_glaze INTERFACE glaze::glaze)
    else()
        # glaze's CMakeLists.txt needs CMake 3.31. The headers are all that is needed, so it is not added, and the
        # target below sets the include path and the MSVC conformance flags that glaze's target would.
        FetchContent_Declare(
            glaze
            GIT_REPOSITORY https://github.com/stephenberry/glaze.git
            GIT_TAG v9.1.0
            GIT_SHALLOW TRUE
            SOURCE_SUBDIR no-cmake
        )
        FetchContent_MakeAvailable(glaze)
        target_include_directories(jspdlog_test_glaze SYSTEM INTERFACE ${glaze_SOURCE_DIR}/include)
        target_compile_options(jspdlog_test_glaze INTERFACE "$<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor;/Zc:lambda>")
    endif()
    add_executable(jspdlog_glaze_interop_test test_glaze_interop.cpp glaze.cpp)
    target_link_libraries(jspdlog_glaze_interop_test PRIVATE jspdlog::jspdlog Catch2::Catch2WithMain jspdlog_test_glaze)
    target_compile_features(jspdlog_glaze_interop_test PRIVATE cxx_std_23)
    jspdlog_set_warnings(jspdlog_glaze_interop_test)
    catch_discover_tests(jspdlog_glaze_interop_test)
endif()

# install_smoke is a separate standalone project (see install_smoke/CMakeLists.txt)
# that has to find_package() jspdlog from an installed tree. It is driven from
# CI as a top-level configure, not added as a subdirectory here, because the
# find_package would otherwise fail before jspdlog is installed.

# Fuzz targets, replayed as ordinary tests. They parse every line with nlohmann/json.
if(JSPDLOG_TEST_WITH_NLOHMANN)
    add_subdirectory(fuzz)
endif()
