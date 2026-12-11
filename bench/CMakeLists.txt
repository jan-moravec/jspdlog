# Single-thread benchmark. Built only with JSPDLOG_BUILD_BENCH; use the "bench" preset.
add_executable(jspdlog_bench bench.cpp)
target_link_libraries(jspdlog_bench PRIVATE jspdlog::jspdlog)
jspdlog_set_warnings(jspdlog_bench)

# Splits a call into stages and compares each with plain spdlog.
add_executable(jspdlog_overhead overhead.cpp)
target_link_libraries(jspdlog_overhead PRIVATE jspdlog::jspdlog)
jspdlog_set_warnings(jspdlog_overhead)
