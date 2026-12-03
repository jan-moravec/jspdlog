// Includes <windows.h> without NOMINMAX before every header of jspdlog that needs no other library, as many Windows
// programs do. Its min and max macros must not break the headers. Built on Windows only.

// windows.h must come first, so include sorting must not move it.
// clang-format off
#include <windows.h>
// clang-format on

#include <jspdlog/error_handler.h>
#include <jspdlog/factories.h>
#include <jspdlog/jspdlog.h>
#include <jspdlog/macros.h>
#include <jspdlog/presets.h>
#include <jspdlog/testing.h>
#include <jspdlog/trace.h>

#include <catch2/catch_test_macros.hpp>

#include <string>

TEST_CASE("windows_h: the headers work after windows.h without NOMINMAX")
{
    jspdlog::json_options options = jspdlog::testing::stable_options();
    options.max_line_size = 200;
    auto [log, sink] = jspdlog::testing::make_capture_logger("app", options);
    log.info({"bytes", jspdlog::as_base64(std::string("ab"))}, "hello");
    CHECK(sink->last() == R"({"logger":"app","level":"info","bytes":"YWI=","message":"hello"})");
}
