cmake_minimum_required(VERSION 3.16)

project(
    jspdlog
    VERSION 0.10.0
    DESCRIPTION "JSON-lines logging for C++ with typed fields and explicit context, on spdlog's sinks."
    HOMEPAGE_URL "https://github.com/jan-moravec/jspdlog"
    LANGUAGES CXX
)

# Detect whether we are the top-level project; only then turn on tests/examples
# by default. Users embedding via add_subdirectory get a quiet build.
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(JSPDLOG_IS_TOP_LEVEL ON)
else()
    set(JSPDLOG_IS_TOP_LEVEL OFF)
endif()

option(JSPDLOG_BUILD_TESTS "Build jspdlog unit tests" ${JSPDLOG_IS_TOP_LEVEL})
option(JSPDLOG_BUILD_EXAMPLES "Build jspdlog examples" ${JSPDLOG_IS_TOP_LEVEL})
option(JSPDLOG_INSTALL "Generate install rules for jspdlog" ${JSPDLOG_IS_TOP_LEVEL})
option(JSPDLOG_BUILD_FUZZERS "Build libFuzzer targets (Clang only)" OFF)
option(JSPDLOG_BUILD_BENCH "Build the benchmark program" OFF)
option(JSPDLOG_WARNINGS_AS_ERRORS "Treat warnings in jspdlog's tests and examples as errors" OFF)
# The JSPDLOG_TEST_WITH_* options are declared in test/CMakeLists.txt, next to the tests that use them.

# Dependencies fetched with FetchContent are marked SYSTEM (CMake >= 3.25), so the strict warnings applied to the
# tests and examples report jspdlog's header only, not spdlog's, {fmt}'s or Catch2's.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.25)
    set(JSPDLOG_FETCH_SYSTEM SYSTEM)
else()
    set(JSPDLOG_FETCH_SYSTEM "")
endif()

# --- Find spdlog --------------------------------------------------------------
# The only dependency ({fmt} comes with it). Both spdlog v1.x (>= 1.12) and
# v2.x are supported. In this order, jspdlog uses an spdlog::spdlog target that
# the including project already has, an installed spdlog, or it fetches
# JSPDLOG_SPDLOG_GIT_TAG. The default is the latest v1 release. spdlog v2 has
# no release yet: docs/install.md names the v2.x commit that CI tests.
set(JSPDLOG_SPDLOG_GIT_TAG "v1.17.0" CACHE STRING "spdlog tag/commit to fetch when the project has no spdlog")
# A target of the including project, added with add_subdirectory or FetchContent, has no version here; the header
# checks it at compile time.
if(NOT TARGET spdlog::spdlog)
    find_package(spdlog CONFIG QUIET)
endif()
if(spdlog_FOUND AND spdlog_VERSION VERSION_LESS 1.12)
    message(FATAL_ERROR "jspdlog requires spdlog >= 1.12, found ${spdlog_VERSION}")
endif()
if(NOT TARGET spdlog::spdlog)
    include(FetchContent)
    # A shallow clone needs a tag or branch name: git cannot clone a commit hash at depth 1.
    if(JSPDLOG_SPDLOG_GIT_TAG MATCHES "^[0-9a-fA-F]+$")
        set(JSPDLOG_SPDLOG_SHALLOW FALSE)
    else()
        set(JSPDLOG_SPDLOG_SHALLOW TRUE)
    endif()
    FetchContent_Declare(
        spdlog
        GIT_REPOSITORY https://github.com/gabime/spdlog.git
        GIT_TAG ${JSPDLOG_SPDLOG_GIT_TAG}
        GIT_SHALLOW ${JSPDLOG_SPDLOG_SHALLOW}
        ${JSPDLOG_FETCH_SYSTEM}
    )
    # Ship spdlog alongside jspdlog on `cmake --install` when we fetched it.
    set(SPDLOG_INSTALL ${JSPDLOG_INSTALL} CACHE BOOL "")
    FetchContent_MakeAvailable(spdlog)
endif()

# --- The library: a header-only INTERFACE target ------------------------------
add_library(jspdlog INTERFACE)
add_library(jspdlog::jspdlog ALIAS jspdlog)

target_compile_features(jspdlog INTERFACE cxx_std_17)
target_include_directories(
    jspdlog
    INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include> $<INSTALL_INTERFACE:include>
)
target_link_libraries(jspdlog INTERFACE spdlog::spdlog)
# {fmt} requires /utf-8 on MSVC. fmt and spdlog set it on their own targets, but an installed spdlog package can lose
# it, so jspdlog adds it too, as its installed package does.
target_compile_options(jspdlog INTERFACE "$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:MSVC>>:/utf-8>")

# --- Install rules ------------------------------------------------------------
# jspdlog is a pure INTERFACE (header-only) target. To stay friendly to users
# who pull spdlog via FetchContent (which is incompatible with install(EXPORT)),
# we install only the header and a hand-rolled config file that recreates the
# INTERFACE IMPORTED target at find_package() time.
if(JSPDLOG_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)

    install(
        DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/include/jspdlog
        DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
        FILES_MATCHING
        PATTERN "*.h"
    )

    set(JSPDLOG_INSTALL_CMAKEDIR ${CMAKE_INSTALL_LIBDIR}/cmake/jspdlog)

    configure_package_config_file(
        ${CMAKE_CURRENT_SOURCE_DIR}/cmake/jspdlogConfig.cmake.in
        ${CMAKE_CURRENT_BINARY_DIR}/jspdlogConfig.cmake
        INSTALL_DESTINATION ${JSPDLOG_INSTALL_CMAKEDIR}
        PATH_VARS CMAKE_INSTALL_INCLUDEDIR
    )

    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/jspdlogConfigVersion.cmake
        COMPATIBILITY SameMinorVersion # 0.x: minor versions may break the API
        ARCH_INDEPENDENT
    )

    install(
        FILES ${CMAKE_CURRENT_BINARY_DIR}/jspdlogConfig.cmake ${CMAKE_CURRENT_BINARY_DIR}/jspdlogConfigVersion.cmake
        DESTINATION ${JSPDLOG_INSTALL_CMAKEDIR}
    )
endif()

# --- Tests and examples -------------------------------------------------------
if(JSPDLOG_BUILD_TESTS OR JSPDLOG_BUILD_EXAMPLES OR JSPDLOG_BUILD_BENCH)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/CompilerWarnings.cmake)
endif()

if(JSPDLOG_BUILD_TESTS)
    enable_testing()
    add_subdirectory(test)
endif()
# The fuzz targets are part of the tests, and parse the lines with nlohmann/json.
if(JSPDLOG_BUILD_FUZZERS AND (NOT JSPDLOG_BUILD_TESTS OR NOT JSPDLOG_TEST_WITH_NLOHMANN))
    message(FATAL_ERROR "JSPDLOG_BUILD_FUZZERS needs JSPDLOG_BUILD_TESTS=ON and JSPDLOG_TEST_WITH_NLOHMANN=ON")
endif()

if(JSPDLOG_BUILD_EXAMPLES)
    add_subdirectory(example)
endif()

if(JSPDLOG_BUILD_BENCH)
    add_subdirectory(bench)
endif()
