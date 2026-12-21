// jspdlog/testing.h: the capture sink and the logger that writes to it.

#include <jspdlog/testing.h>

#include "test_support.h"

#include <spdlog/pattern_formatter.h>

#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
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

TEST_CASE("testing: keys_of lists the top-level keys in order, repeated ones each time", "[testing]")
{
    using strings = std::vector<std::string>;
    CHECK(
        testing::keys_of(R"({"logger":"test","level":"info","message":"hi"})") == strings{"logger", "level", "message"}
    );
    CHECK(testing::keys_of(R"({"a":1,"b":2,"a":3})") == strings{"a", "b", "a"});
    CHECK(testing::keys_of("{}").empty());
    // Keys inside nested objects and arrays are not looked at.
    const std::string nested = R"({"a":{"x":1,"y":[{"z":2}]},"b":[1,{"w":3}],"c":"{\"q\":1}"})";
    CHECK(testing::keys_of(nested) == strings{"a", "b", "c"});
    // Raw JSON with white space.
    CHECK(testing::keys_of(R"({"a": { "x" : 1 } ,"b":  [ 1 , 2 ]})") == strings{"a", "b"});
    // A key keeps its escapes.
    const std::string escaped = R"({"a\"b":1,"c\\d":2})";
    CHECK(testing::keys_of(escaped) == strings{R"(a\"b)", R"(c\\d)"});
}

TEST_CASE("testing: duplicate_keys lists each repeated key once, in the order of its first repeat", "[testing]")
{
    using strings = std::vector<std::string>;
    CHECK(testing::duplicate_keys(R"({"a":1,"b":2})").empty());
    CHECK(testing::duplicate_keys("{}").empty());
    CHECK(testing::duplicate_keys(R"({"a":1,"b":2,"b":3,"a":4,"b":5})") == strings{"b", "a"});
    // A nested key that equals a top-level key is not a repeat.
    CHECK(testing::duplicate_keys(R"({"a":{"a":1},"b":2})").empty());
}

TEST_CASE("testing: value_of returns the JSON text of a value", "[testing]")
{
    const std::string line = R"({"n":42,"s":"a \"q\" \\ b","t":true,"z":null,"o":{"k":[1,2]},"r": { "k" : 1 } ,"n":7})";
    CHECK(testing::value_of(line, "n") == "42"); // the first of a repeated key
    const std::string quoted = R"("a \"q\" \\ b")";
    CHECK(testing::value_of(line, "s") == quoted);
    CHECK(testing::value_of(line, "t") == "true");
    CHECK(testing::value_of(line, "z") == "null");
    CHECK(testing::value_of(line, "o") == R"({"k":[1,2]})");
    CHECK(testing::value_of(line, "r") == R"({ "k" : 1 })");
    CHECK_FALSE(testing::value_of(line, "k").has_value()); // only top-level keys
    CHECK_FALSE(testing::value_of(line, "missing").has_value());
    CHECK_FALSE(testing::value_of("{}", "n").has_value());
}

TEST_CASE("testing: the line readers throw for text that is not one JSON object", "[testing]")
{
    for (const char *text :
         {"", "plain text", "[1,2]", "{", "}", R"({"a":1)", R"({"a" 1})", R"({"a":1} x)", R"({a:1})"})
    {
        CAPTURE(text);
        CHECK_THROWS_AS(testing::keys_of(text), std::invalid_argument);
        CHECK_THROWS_AS(testing::duplicate_keys(text), std::invalid_argument);
        CHECK_THROWS_AS(testing::value_of(text, "a"), std::invalid_argument);
        CHECK_THROWS_AS(testing::string_of(text, "a"), std::invalid_argument);
    }
}

TEST_CASE("testing: string_of decodes a string value", "[testing]")
{
    const std::string line = R"({"s":"127.0.0.1:5120","e":"","p":"C:\\logs\\app.log","r": "x" ,"s":"second"})";
    CHECK(testing::string_of(line, "s") == "127.0.0.1:5120"); // the first of a repeated key
    CHECK(testing::string_of(line, "e") == "");
    const std::string path = "C:\\logs\\app.log";
    CHECK(testing::string_of(line, "p") == path);
    CHECK(testing::string_of(line, "r") == "x"); // white space around a raw value
    CHECK_FALSE(testing::string_of(line, "missing").has_value());
    CHECK_FALSE(testing::string_of("{}", "s").has_value());
}

TEST_CASE("testing: string_of decodes every escape", "[testing]")
{
    const std::string short_escapes = R"({"s":"\" \\ \/ \b \f \n \r \t"})";
    CHECK(testing::string_of(short_escapes, "s") == std::string("\" \\ / \b \f \n \r \t"));

    static constexpr std::string_view HEX = "0123456789abcdef";
    std::string controls = R"({"s":")";
    std::string expected;
    for (std::size_t c = 0; c < 0x20U; ++c)
    {
        controls += "\\u00";
        controls.push_back(HEX[c / HEX.size()]);
        controls.push_back(HEX[c % HEX.size()]);
        expected.push_back(static_cast<char>(c));
    }
    controls += R"("})";
    CHECK(testing::string_of(controls, "s") == expected);

    // Upper and lower case hex, two- and three-byte UTF-8, and a surrogate pair for U+1F600.
    const std::string unicode = R"({"s":"\u00e9\u00C9 \u20ac \ud83d\ude00 \uD83D\uDE00"})";
    CHECK(testing::string_of(unicode, "s") == "\xC3\xA9\xC3\x89 \xE2\x82\xAC \xF0\x9F\x98\x80 \xF0\x9F\x98\x80");
    // The code points just above the surrogates, and the highest pair, U+10FFFF.
    const std::string edges = R"({"s":"\ue000\uffff\udbff\udfff"})";
    CHECK(testing::string_of(edges, "s") == "\xEE\x80\x80\xEF\xBF\xBF\xF4\x8F\xBF\xBF");
    // Raw UTF-8 and bytes that are not UTF-8 are copied unchanged.
    CHECK(testing::string_of("{\"s\":\"\xC3\xA9\xFF\"}", "s") == "\xC3\xA9\xFF");
}

TEST_CASE("testing: string_of throws for a value that is not a valid JSON string", "[testing]")
{
    for (const char *line : {
             R"({"a":1})",
             R"({"a":null})",
             R"({"a":true})",
             R"({"a":{"b":"c"}})",
             R"({"a":["c"]})",
             R"({"a":"\x"})",
             R"({"a":"\u12"})",
             R"({"a":"\u12g4"})",
             R"({"a":"\ud83d"})",
             R"({"a":"\ud83dx"})",
             R"({"a":"\ud83d\u0041"})",
             R"({"a":"\ud83d\ue000"})",
             R"({"a":"\ud83d\n"})",
             R"({"a":"\ude00"})",
             R"({"a":"\ude00\ud83d"})",
             "{\"a\":\"tab\there\"}",
         })
    {
        CAPTURE(line);
        CHECK_THROWS_AS(testing::string_of(line, "a"), std::invalid_argument);
    }
}

TEST_CASE("testing: string_of reads a nested string from the text that value_of gives", "[testing]")
{
    const auto [logger, sink] = testing::make_capture_logger("test", [] {
        auto options = testing::stable_options();
        options.source.enabled = true;
        return options;
    }());
    logger.info("with source");
    // An empty text, for a line without the key, makes every string_of call below throw.
    const std::string source = testing::value_of(sink->last(), "source").value_or("");
    CHECK(testing::string_of(source, "file") == "test_testing.cpp");
    CHECK(testing::string_of(source, "function").has_value());
    CHECK_THROWS_AS(testing::string_of(source, "line"), std::invalid_argument);
}

TEST_CASE("testing: string_of gives back what was logged", "[testing]")
{
    const auto [logger, sink] = testing::make_capture_logger();
    std::string text = "quote \" backslash \\ slash / tab \t newline \n nul ";
    text.push_back('\0');
    text += " \x01\x1f\x7f \xC3\xA9t\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80 C:\\logs\\app.log";
    logger.info({"text", text}, text);
    CHECK(testing::string_of(sink->last(), "text") == text);
    CHECK(testing::string_of(sink->last(), "message") == text);

    // jspdlog writes U+FFFD for each maximal invalid subpart of the bytes, and string_of reads it as such.
    logger.info({"text", std::string_view{"a\xC3z\xFF"}}, "invalid");
    CHECK(testing::string_of(sink->last(), "text") == "a\xEF\xBF\xBDz\xEF\xBF\xBD");
}

TEST_CASE("testing: lines_with finds lines by the whole message", "[testing]")
{
    const auto [logger, sink] = testing::make_capture_logger();
    logger.info({"id", 1}, "plain");
    logger.info({"id", 2}, R"(say "hi" \ now)");
    logger.info({"id", 3}, "plain");
    logger.info({"note", "plain"}, "other");                                      // a field value equal to a message
    logger.info({"inner", jspdlog::raw_json{R"({"message":"plain"})"}}, "third"); // a nested message key
    logger.info("plain text, longer");

    CHECK(sink->lines_with("plain") == std::vector<std::string>{sink->lines()[0], sink->lines()[2]});
    const std::string message = R"(say "hi" \ now)";
    CHECK(sink->lines_with(message) == std::vector<std::string>{sink->lines()[1]});
    CHECK(sink->lines_with("plain text").empty());
    CHECK(sink->lines_with("absent").empty());
}

TEST_CASE("testing: lines_with takes the message key of a preset, and throws for other lines", "[testing]")
{
    const auto [logger, sink] = testing::make_capture_logger("test", [] {
        auto options = testing::stable_options();
        options.message_key = "body";
        return options;
    }());
    logger.info("hello");
    CHECK(sink->lines_with("hello").empty());
    CHECK(sink->lines_with("hello", "body").size() == 1);

    // A sink with another formatter holds lines that are not JSON objects.
    const auto plain = std::make_shared<testing::capture_sink>();
    plain->set_formatter(std::make_unique<spdlog::pattern_formatter>("%v"));
    spdlog::logger text_logger("text", plain);
    text_logger.info("not json");
    CHECK_THROWS_AS(plain->lines_with("not json"), std::invalid_argument);
}
