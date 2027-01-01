# nlohmann/json is only used by one example, fetched lazily.
include(FetchContent)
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

foreach(
    name
    00_readme
    01_console
    02_rotating_file
    03_fields
    04_custom_sink
    05_async
    06_nlohmann_raw_json
    07_third_party
    08_source_location
    09_value_types
    10_lazy_values
    11_presets
    12_factories
    13_trace_context
    14_exception_ptr
    15_testing
    16_libraries
    17_error_handler
    18_best_practices
)
    add_executable(example_${name} ${name}.cpp)
    target_link_libraries(example_${name} PRIVATE jspdlog::jspdlog)
    jspdlog_set_warnings(example_${name})
endforeach()
target_link_libraries(example_06_nlohmann_raw_json PRIVATE nlohmann_json::nlohmann_json)
