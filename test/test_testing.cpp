// jspdlog/testing.h: the capture sink and the logger that writes to it.

#include <jspdlog/testing.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace testing = jspdlog::testing;

TEST_CASE("testing: a capture logger keeps every line without its terminator", "[testing]")
{
    const auto [logger, sink] = testing::make_capture_logger();
    CHECK(logger.name() == "test");
    CHECK(logger.log_level() == jspdlog::level::trace);

    logger.trace("one");
    logger.info({"order_id", 42}, "checked out");

    const std::vector<std::string> expected = {
        R"({"logger":"test","level":"trace","message":"one"})",
        R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})",
    };
    CHECK(sink->lines() == expected);
    CHECK(sink->last() == expected.back());
}

TEST_CASE("testing: last and lines of an empty sink", "[testing]")
{
    const testing::capture_sink sink;
    CHECK(sink.last().empty());
    CHECK(sink.lines().empty());
}

TEST_CASE("testing: clear removes the lines", "[testing]")
{
    const auto capture = testing::make_capture_logger("app");
    capture.logger.info("a");
    const std::vector<std::string> copy = capture.sink->lines();
    capture.sink->clear();
    CHECK(capture.sink->lines().empty());
    CHECK(capture.sink->last().empty());
    // The copy is the caller's.
    REQUIRE(copy.size() == 1);

    capture.logger.info("b");
    CHECK(capture.sink->last() == R"({"logger":"app","level":"info","message":"b"})");
}

TEST_CASE("testing: a sink created on its own takes the formatter that is installed", "[testing]")
{
    const auto sink = std::make_shared<testing::capture_sink>();
    auto options = testing::stable_options();
    // Both characters of a Windows terminator are removed.
    options.eol = "\r\n";
    jspdlog::install_json_formatter(*sink, options);
    const auto plain = std::make_shared<spdlog::logger>("plain", sink);
    plain->info("hi");
    CHECK(sink->last() == R"({"logger":"plain","level":"info","message":"hi"})");
}

TEST_CASE("testing: a line that is only a terminator is kept as an empty line, and flush keeps the lines", "[testing]")
{
    const auto capture = testing::make_capture_logger();
    // An empty pattern writes the platform's terminator and nothing else.
    capture.sink->set_pattern("");
    capture.logger.info("gone");
    capture.logger.flush();
    CHECK(capture.sink->lines() == std::vector<std::string>{""});
}

TEST_CASE("testing: lines from several threads", "[testing]")
{
    static constexpr int THREADS = 4;
    static constexpr int LINES = 200;
    const auto capture = testing::make_capture_logger();
    std::vector<std::thread> threads;
    threads.reserve(THREADS);
    for (int t = 0; t < THREADS; ++t)
    {
        threads.emplace_back([&capture, t] {
            for (int i = 0; i < LINES; ++i)
            {
                capture.logger.info({"thread_index", t}, "m");
                // Reading while others write is allowed.
                static_cast<void>(capture.sink->last());
            }
        });
    }
    for (std::thread &thread : threads)
    {
        thread.join();
    }
    const std::vector<std::string> lines = capture.sink->lines();
    REQUIRE(lines.size() == THREADS * LINES);
    for (const std::string &line : lines)
    {
        CHECK(test_support::is_single_json_object(line));
    }
}

TEST_CASE("testing: stable_options leaves out the timestamp, the process and the thread only", "[testing]")
{
    const jspdlog::json_options defaults;
    const jspdlog::json_options stable = testing::stable_options();
    CHECK_FALSE(stable.timestamp.key.has_value());
    CHECK_FALSE(stable.process_key.has_value());
    CHECK_FALSE(stable.thread_key.has_value());
    CHECK(stable.eol == "\n");
    // Every other header field and key is the default.
    CHECK(stable.logger_key == defaults.logger_key);
    CHECK(stable.level_key == defaults.level_key);
    CHECK(stable.severity_key == defaults.severity_key);
    CHECK(stable.source.enabled == defaults.source.enabled);
    CHECK(stable.source.flat == defaults.source.flat);
    CHECK(stable.source.key == defaults.source.key);
    CHECK(stable.source.file == defaults.source.file);
    CHECK(stable.source.line == defaults.source.line);
    CHECK(stable.source.function == defaults.source.function);
    CHECK(stable.message_key == defaults.message_key);
    CHECK(stable.exception.key == defaults.exception.key);
    CHECK(stable.exception.type == defaults.exception.type);
    CHECK(stable.exception.message == defaults.exception.message);
    CHECK(stable.exception.cause == defaults.exception.cause);
    CHECK(stable.static_fields.empty());

    const std::vector<std::string> reserved = {"logger", "level", "message"};
    CHECK(jspdlog::reserved_keys(stable) == reserved);
}

TEST_CASE("testing: a capture logger takes other options", "[testing]")
{
    auto options = testing::stable_options();
    options.severity_key = "severity";
    const auto capture = testing::make_capture_logger("t", options);
    capture.logger.warn("w");
    CHECK(capture.sink->last() == R"({"logger":"t","level":"warning","severity":13,"message":"w"})");

    options.severity_key = "level";
    CHECK_THROWS_AS(testing::make_capture_logger("t", options), std::invalid_argument);
}
