cmake_minimum_required(VERSION 3.16)
project(jspdlog_subdirectory_smoke LANGUAGES CXX)

# A project that adds spdlog itself and then jspdlog with add_subdirectory. jspdlog must use that spdlog::spdlog target
# instead of fetching a second spdlog, which would fail on the duplicate target. Typical CI usage:
#   cmake -S test/subdirectory_smoke -B build-subdirectory
#   cmake --build build-subdirectory
# The project's own spdlog is fetched under another name, so only the existing target can tell jspdlog about it.
include(FetchContent)
set(SMOKE_SPDLOG_GIT_TAG "v1.17.0" CACHE STRING "spdlog tag/commit that this project adds itself")
FetchContent_Declare(own_spdlog GIT_REPOSITORY https://github.com/gabime/spdlog.git GIT_TAG ${SMOKE_SPDLOG_GIT_TAG})
FetchContent_MakeAvailable(own_spdlog)

add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. jspdlog)

FetchContent_GetProperties(spdlog)
if(spdlog_POPULATED)
    message(FATAL_ERROR "jspdlog fetched spdlog although the project has an spdlog::spdlog target")
endif()

add_executable(jspdlog_subdirectory_smoke ../install_smoke/main.cpp)
target_link_libraries(jspdlog_subdirectory_smoke PRIVATE jspdlog::jspdlog)
target_compile_definitions(jspdlog_subdirectory_smoke PRIVATE JSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)
