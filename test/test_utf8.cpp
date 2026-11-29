// Invalid UTF-8 is replaced on every path that writes a string. This file is compiled twice, the second time with line
// separator escaping, so the expected text of the separators is chosen by the macro.

#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <stdexcept>
#include <string>
#include <string_view>

using test_support::deterministic_options;
using test_support::fixture;

// Escapes stay in ordinary literals: MSVC reads a backslash-u in a raw string as the character it names, and the
// separators U+2028 and U+2029 are the point of some cases. Test code does not care about temporary strings.
// NOLINTBEGIN(modernize-raw-string-literal,misc-misleading-bidirectional,performance-inefficient-string-concatenation)

namespace
{

struct utf8_case
{
    std::string_view input;
    std::string_view written; // Expected output, before JSON quoting rules apply.
};

// U+FFFD in UTF-8, one per maximal invalid subpart.
#define FFFD "\xEF\xBF\xBD"

constexpr utf8_case CASES[] = {
    {"ascii", "ascii"},
    {"\xC3\xA9", "\xC3\xA9"},                  // valid, 2 bytes
    {"\xE2\x82\xAC", "\xE2\x82\xAC"},          // valid, 3 bytes
    {"\xF0\x9F\x98\x80", "\xF0\x9F\x98\x80"},  // valid, 4 bytes
    {"a\xC3", "a" FFFD},                       // truncated at the end
    {"a\xC3z", "a" FFFD "z"},                  // truncated before ASCII
    {"\xE2\x82", FFFD},                        // one maximal subpart
    {"\xE2\x82z", FFFD "z"},                   // the same, followed by ASCII
    {"\xF0\x9F\x98", FFFD},                    // 4-byte start cut after 3 bytes
    {"\xF0\x80\x80", FFFD FFFD FFFD},          // 80 cannot follow F0
    {"\xED\xA0\x80", FFFD FFFD FFFD},          // surrogate
    {"\xF4\x90\x80\x80", FFFD FFFD FFFD FFFD}, // above U+10FFFF
    {"\xC0\xAF", FFFD FFFD},                   // overlong
    {"\xE0\x80\xAF", FFFD FFFD FFFD},          // overlong, 3 bytes
    {"\xC1\xBF", FFFD FFFD},                   // overlong
    {"\x80", FFFD},                            // lone continuation byte
    {"a\xBFz", "a" FFFD "z"},                  // lone continuation byte in text
    {"\xFF", FFFD},
    {"\xFE\xFF", FFFD FFFD},
    {"\xF5\x80\x80\x80", FFFD FFFD FFFD FFFD}, // F5 never starts a sequence
    {"\xC3\xA9t\xC3\xA9 \xFF end", "\xC3\xA9t\xC3\xA9 " FFFD " end"},
    {"\xC3\xA9\xC3", "\xC3\xA9" FFFD}, // valid then truncated
};

#undef FFFD

// The line must be one object, and the decoded string must hold the expected text.
void check_line(const std::string &line, const std::string &expected_text, const std::string &path)
{
    INFO(path << ": " << line);
    CHECK(line.find('\n') == std::string::npos);
#ifdef JSPDLOG_TEST_NLOHMANN
    const auto parsed = nlohmann::json::parse(line, nullptr, false);
    REQUIRE(parsed.is_object());
    // Each path writes the text under exactly one key or as exactly one value, found by the caller.
    CHECK(line.find(expected_text) != std::string::npos);
#else
    static_cast<void>(expected_text);
#endif
}

} // namespace

TEST_CASE("utf8: invalid bytes are replaced on every path", "[utf8]")
{
    for (const utf8_case &c : CASES)
    {
        const std::string text(c.written);
        const std::string input(c.input);
        INFO("input: " << input);

        const fixture f;
        // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros, so the lines are built first.
        const std::string head = R"({"logger":"t","level":"info",)";

        // "a value, in a braced list, a lazy value, a fields object and bound context"
        {
            const std::string expected = head + "\"k\":\"" + text + "\"}";
            f.logger.info({"k", c.input});
            CHECK(f.last() == expected);
            check_line(f.last(), text, "braced list value");

            f.logger.info({"k", [&]() -> const std::string & { return input; }});
            CHECK(f.last() == expected);

            f.logger.info(jspdlog::fields{"k", c.input});
            CHECK(f.last() == expected);

            f.logger.with(jspdlog::fields{"k", c.input}).info(jspdlog::fields{});
            CHECK(f.last() == expected);

            f.logger.with({"k", c.input}).info(jspdlog::fields{});
            CHECK(f.last() == expected);
        }
        // "a key, in a braced list, a fields object and bound context"
        {
            const std::string expected = head + "\"" + text + "\":1}";
            f.logger.info({c.input, 1});
            CHECK(f.last() == expected);
            check_line(f.last(), text, "braced list key");

            f.logger.info(jspdlog::fields{c.input, 1});
            CHECK(f.last() == expected);

            f.logger.with(jspdlog::fields{c.input, 1}).info(jspdlog::fields{});
            CHECK(f.last() == expected);
        }
        // "a message, as a format argument and as a runtime string"
        {
            const std::string expected = head + "\"message\":\"" + text + "\"}";
            f.logger.info("{}", c.input);
            CHECK(f.last() == expected);
            check_line(f.last(), text, "format argument");

            f.logger.info(input);
            CHECK(f.last() == expected);
        }
        // "the logger name"
        {
            const fixture named(input);
            named.logger.info("m");
            const std::string expected = R"({"logger":")" + text + R"(","level":"info","message":"m"})";
            CHECK(named.last() == expected);
            check_line(named.last(), text, "logger name");
        }
        // "a foreign payload"
        {
            const std::string expected = head + "\"message\":\"" + text + "\"}";
            f.logger.spdlog_logger()->info(input);
            CHECK(f.last() == expected);
            check_line(f.last(), text, "foreign payload");
        }
        // "the call site"
        {
            auto opts = deterministic_options();
            opts.source_key = "src";
            const fixture sourced("t", opts);
            sourced.logger.spdlog_logger()->log(
                spdlog::source_loc{"f.cpp", 7, input.c_str()}, jspdlog::level::info, "m"
            );
            const std::string expected = R"({"logger":"t","level":"info","src":{"file":"f.cpp","line":7,"function":")" +
                                         text + R"("},"message":"m"})";
            CHECK(sourced.last() == expected);
            check_line(sourced.last(), text, "function");

            // The file name, which is cut after the last slash first.
            const std::string file = "dir/" + input;
            sourced.logger.spdlog_logger()->log(spdlog::source_loc{file.c_str(), 7, "fn"}, jspdlog::level::info, "m");
            const std::string expected_file = R"({"logger":"t","level":"info","src":{"file":")" + text +
                                              R"(","line":7,"function":"fn"},"message":"m"})";
            CHECK(sourced.last() == expected_file);
            check_line(sourced.last(), text, "file");
        }
        // "a key in the options"
        {
            auto opts = deterministic_options();
            opts.logger_key = input;
            const fixture keyed("t", opts);
            keyed.logger.info("m");
            const std::string expected = "{\"" + text + "\":\"t\",\"level\":\"info\",\"message\":\"m\"}";
            CHECK(keyed.last() == expected);
            check_line(keyed.last(), text, "option key");
        }
        // "a level name"
        {
            auto opts = deterministic_options();
            opts.level_names = {{input, input, input, input, input, input, input}};
            const fixture named("t", opts);
            named.logger.info("m");
            const std::string expected = R"({"logger":"t","level":")" + text + R"(","message":"m"})";
            CHECK(named.last() == expected);
        }
    }
}

TEST_CASE("utf8: a long text with invalid bytes in the middle", "[utf8]")
{
    // The invalid bytes sit past the point where short texts end, in the middle of a run of valid text.
    const std::string prefix(1000, 'a');
    const std::string suffix = "\xC3\xA9" + std::string(1000, 'b');
    const std::string input = prefix + "\xFF" + suffix;
    const fixture f;
    f.logger.info(input);
    const std::string expected =
        R"({"logger":"t","level":"info","message":")" + prefix + "\xEF\xBF\xBD" + suffix + "\"}";
    CHECK(f.last() == expected);
}

TEST_CASE("utf8: raw_json is written unchanged", "[utf8]")
{
    const fixture f;
    f.logger.info({"k", jspdlog::raw_json{"\"\xFF\""}});
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"k\":\"\xFF\"}";
    CHECK(f.last() == expected);
}

TEST_CASE("utf8: the separators U+2028 and U+2029", "[utf8]")
{
    const fixture f;
    f.logger.info("a\xE2\x80\xA8z\xE2\x80\xA9y");
#if JSPDLOG_ESCAPE_LINE_SEPARATORS
    // Not a raw string: MSVC reads a backslash-u sequence in a raw string as the character it names.
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"message\":\"a\\u2028z\\u2029y\"}";
#else
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"message\":\"a\xE2\x80\xA8z\xE2\x80\xA9y\"}";
#endif
    CHECK(f.last() == expected);

    // Neighbors of the separators are not separators.
    f.logger.info("\xE2\x80\xA7\xE2\x80\xAA");
    const std::string neighbors = "{\"logger\":\"t\",\"level\":\"info\",\"message\":\"\xE2\x80\xA7\xE2\x80\xAA\"}";
    CHECK(f.last() == neighbors);
}

#ifdef JSPDLOG_TEST_NLOHMANN
TEST_CASE("utf8: a line decodes to the replaced text", "[utf8]")
{
    const fixture f;
    f.logger.info("a\xFFz");
    CHECK(test_support::message_of(f.last()) == "a\xEF\xBF\xBDz");
    f.logger.info({"k\xC3", "v\xE2\x82"}, "m");
    const auto parsed = nlohmann::json::parse(f.last());
    CHECK(parsed.at("k\xEF\xBF\xBD").get<std::string>() == "v\xEF\xBF\xBD");
}
#endif

// NOLINTEND(modernize-raw-string-literal,misc-misleading-bidirectional,performance-inefficient-string-concatenation)

TEST_CASE("utf8: invalid bytes in exception messages are replaced", "[utf8]")
{
    for (const utf8_case &c : CASES)
    {
        const std::string text(c.written);
        const std::string input(c.input);
        INFO("input: " << input);
        const fixture f;
        const std::runtime_error ex(input);
        const std::string expected =
            R"({"logger":"t","level":"error","error":{"type":"std::runtime_error","message":")" + text + "\"}}";
        f.logger.error(ex);
        CHECK(f.last() == expected);
        f.logger.error({"e", ex});
        const std::string as_value = R"("e":{"type":"std::runtime_error","message":")" + text + "\"}";
        CHECK(f.last().find(as_value) != std::string::npos);
    }
}
