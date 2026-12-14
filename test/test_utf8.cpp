// Invalid UTF-8 is replaced on every path that writes a string.

#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <stdexcept>
#include <string>
#include <string_view>

using test_support::deterministic_options;
using test_support::fixture;

// The literals are ordinary, not raw, because the bytes under test are written as escapes. Test code does not care
// about temporary strings.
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
        // "a key, in a braced list and a fields object, which rejects one with invalid UTF-8"
        {
            const std::string expected = head + "\"" + text + "\":1}";
            f.logger.info({c.input, 1});
            CHECK(f.last() == expected);
            check_line(f.last(), text, "braced list key");

            if (input == text)
            {
                f.logger.info(jspdlog::fields{c.input, 1});
                CHECK(f.last() == expected);
            }
            else
            {
                CHECK_THROWS_AS((jspdlog::fields{c.input, 1}), std::invalid_argument);
            }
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
            opts.source.enabled = true;
            opts.source.key = "src";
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
            if (input == text)
            {
                const fixture keyed("t", opts);
                keyed.logger.info("m");
                const std::string expected = "{\"" + text + "\":\"t\",\"level\":\"info\",\"message\":\"m\"}";
                CHECK(keyed.last() == expected);
                check_line(keyed.last(), text, "option key");
            }
            else
            {
                CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
            }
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

TEST_CASE("utf8: every byte is escaped or replaced at every place in a text", "[utf8]")
{
    // Escaping tests eight bytes at once, so each byte is tried at each place of texts around that size. The bytes next
    // to it are the lowest and the highest that are written as they are.
    for (int value = 0; value <= 0xFF; ++value)
    {
        const char byte = static_cast<char>(static_cast<unsigned char>(value));
        std::string written(1, byte);
        switch (value)
        {
        case '"':
            written = "\\\"";
            break;
        case '\\':
            written = "\\\\";
            break;
        case '\b':
            written = "\\b";
            break;
        case '\f':
            written = "\\f";
            break;
        case '\n':
            written = "\\n";
            break;
        case '\r':
            written = "\\r";
            break;
        case '\t':
            written = "\\t";
            break;
        default:
            if (value < 0x20)
            {
                written = std::string("\\u00") + (value < 0x10 ? "0" : "1") + "0123456789abcdef"[value % 0x10];
            }
            else if (value >= 0x80)
            {
                written = "\xEF\xBF\xBD"; // no byte of 0x80 or more is valid before or after ASCII
            }
            break;
        }
        for (const char neighbor : {' ', '\x7F'})
        {
            for (std::size_t size = 1; size <= 17; ++size)
            {
                for (std::size_t at = 0; at < size; ++at)
                {
                    const std::string before(at, neighbor);
                    const std::string after(size - at - 1, neighbor);
                    const std::string expected = "\"" + before + written + after + "\"";
                    spdlog::memory_buf_t out;
                    jspdlog::detail::append_json_quoted(out, before + byte + after);
                    if (std::string_view{out.data(), out.size()} != expected)
                    {
                        FAIL_CHECK("byte " << value << " at " << at << " of " << size);
                    }
                }
            }
        }
    }
}

TEST_CASE("utf8: two special characters with plain text of any length around them", "[utf8]")
{
    // After an escaped character, escaping goes on in bulk only if the plain text before it was long, so the second
    // special character is reached in both ways, and at every place in a group of eight bytes.
    struct special
    {
        std::string_view text;
        std::string_view written;
    };
    const special specials[] = {{"\n", "\\n"}, {"\"", "\\\""}, {"\xFF", "\xEF\xBF\xBD"}, {"\xC3\xA9", "\xC3\xA9"}};
    const std::size_t lengths[] = {0, 1, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17};
    for (const special &first : specials)
    {
        for (const special &second : specials)
        {
            for (const std::size_t before : lengths)
            {
                for (const std::size_t between : lengths)
                {
                    for (const std::size_t after : lengths)
                    {
                        const std::string a(before, 'a');
                        const std::string b(between, 'b');
                        const std::string c(after, 'c');
                        std::string text = a;
                        text.append(first.text).append(b).append(second.text).append(c);
                        std::string expected = "\"" + a;
                        expected.append(first.written).append(b).append(second.written).append(c).append("\"");
                        spdlog::memory_buf_t out;
                        jspdlog::detail::append_json_quoted(out, text);
                        if (std::string_view{out.data(), out.size()} != expected)
                        {
                            FAIL_CHECK("lengths " << before << ", " << between << ", " << after << " of " << expected);
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("utf8: raw_json is written unchanged", "[utf8]")
{
    const fixture f;
    f.logger.info({"k", jspdlog::raw_json{"\"\xFF\""}});
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"k\":\"\xFF\"}";
    CHECK(f.last() == expected);
}

TEST_CASE("utf8: the separators U+2028 and U+2029 are written as they are", "[utf8]")
{
    const fixture f;
    f.logger.info("a\xE2\x80\xA8z\xE2\x80\xA9y");
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"message\":\"a\xE2\x80\xA8z\xE2\x80\xA9y\"}";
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
