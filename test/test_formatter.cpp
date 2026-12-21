// json_formatter on its own: header combinations, timestamps, call sites, the line terminator and payloads that do not
// come from a json_logger.

#include <jspdlog/error_handler.h>
#include <jspdlog/jspdlog.h>
#include <jspdlog/presets.h>

#include "test_support.h"

#include <spdlog/spdlog.h>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <limits>
#include <regex>
#include <stdexcept>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/wait.h>

#include <unistd.h>
#endif

using jspdlog::fields;
using test_support::deterministic_options;
using test_support::fixture;

namespace
{

// Formats a message with the given payload through a json_formatter and returns the line.
std::string format_payload(jspdlog::json_formatter &formatter, const std::string &payload)
{
    const spdlog::details::log_msg msg("name", jspdlog::level::info, payload);
    spdlog::memory_buf_t buf;
    formatter.format(msg, buf);
    return {buf.data(), buf.size()};
}

jspdlog::json_options no_header_options()
{
    jspdlog::json_options opts = deterministic_options();
    opts.logger_key = std::nullopt;
    opts.level_key = std::nullopt;
    return opts;
}

} // namespace

TEST_CASE("formatter: a direct spdlog call becomes an escaped message", "[formatter]")
{
    const fixture f;
    f.logger.spdlog_logger()->info(R"(a "quoted" {"x":1} line)");
    // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
    const std::string expected = R"({"logger":"t","level":"info","message":"a \"quoted\" {\"x\":1} line"})";
    CHECK(f.last() == expected);

    f.logger.spdlog_logger()->info("x {}", 1);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"x 1"})");

    f.logger.spdlog_logger()->info("");
    CHECK(f.last() == R"({"logger":"t","level":"info","message":""})");
}

TEST_CASE("formatter: a message with line breaks stays on one line", "[formatter]")
{
    const fixture f;
    f.logger.spdlog_logger()->info("one\ntwo\r\nthree\t\x01");
    REQUIRE(f.sink->lines.size() == 1);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"one\ntwo\r\nthree\t\u0001"})");
}

TEST_CASE("formatter: payloads that imitate jspdlog are escaped", "[formatter]")
{
    const fixture f;
    const auto &token = jspdlog::detail::process_token();
    const std::string t(token.data(), token.size());
    const std::string v(1, jspdlog::detail::PAYLOAD_VERSION);
    const auto sizes = [](const char *fields, const char *exception) { return std::string(fields) + exception; };
    const std::string none = sizes("00000000", "00000000");
    const std::vector<std::string> fakes = {
        t.substr(0, 31),                                           // token prefix only
        t + v,                                                     // header cut short
        t + v + "00000000",                                        // header cut short after one size
        t + v + "zzzzzzzz" + "00000000" + R"("m")",                // size not hex
        t + v + sizes("00000006", "0000000A") + R"(,"a":1"m")",    // size not lowercase hex
        t + v + sizes("00000010", "00000000") + ",\"a\":1",        // fields past the end
        t + v + sizes("00000006", "00000004") + R"(,"a":1nul)",    // exception past the end
        t + v + sizes("ffffffff", "ffffffff") + R"(,"a":1"m")",    // sizes that would overflow
        t + v + none + "x",                                        // message not quoted
        t + v + none + "\"x",                                      // message without a closing quote
        t + v + sizes("00000004", "00000000") + "\"a\":",          // fields without a leading comma
        t + v + sizes("00000000", "00000001") + "x",               // exception section of other text
        t + v + sizes("00000000", "00000003") + R"("a")",          // a type without a message
        t + v + sizes("00000000", "00000005") + R"("a""b)",        // a message cut short
        t + v + sizes("00000000", "00000008") + R"(null"a""b")",   // text after null
        t + v + sizes("00000000", "00000007") + R"(null""n)",      // a type that is null
        t + "X" + none + R"("m")",                                 // another version byte
        std::string("jspdlog:") + std::string(24, '!') + v + none, // not a token
    };
    for (const std::string &fake : fakes)
    {
        f.logger.spdlog_logger()->info(fake);
        INFO(fake);
        CHECK(test_support::is_single_json_object(f.last()));
#ifdef JSPDLOG_TEST_NLOHMANN
        CHECK(test_support::message_of(f.last()) == fake);
#endif
    }
}

TEST_CASE("formatter: the token is stable and printable", "[formatter]")
{
    const auto &token = jspdlog::detail::process_token();
    CHECK(&token == &jspdlog::detail::process_token());
    CHECK(std::string(token.data(), 8) == "jspdlog:");
    for (const char c : token)
    {
        CHECK(c >= 0x20);
        CHECK(c < 0x7f);
    }
}

TEST_CASE("formatter: every header key off, with fields and message", "[formatter]")
{
    auto opts = deterministic_options();
    opts.logger_key = std::nullopt;
    opts.level_key = std::nullopt;
    const fixture f("t", opts);

    f.logger.info({"k", 1}, "x");
    CHECK(f.last() == R"({"k":1,"message":"x"})");
    f.logger.info({"k", 1});
    CHECK(f.last() == R"({"k":1})");
    f.logger.info("x");
    CHECK(f.last() == R"({"message":"x"})");
    f.logger.info(jspdlog::fields{});
    CHECK(f.last() == "{}");
    f.logger.spdlog_logger()->info("direct");
    CHECK(f.last() == R"({"message":"direct"})");
}

TEST_CASE("formatter: message_key renames the message for jspdlog and foreign calls", "[formatter]")
{
    auto opts = deterministic_options();
    opts.message_key = "msg";
    const fixture f("t", opts);

    f.logger.info({"k", 1}, "x");
    CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"msg":"x"})");
    f.logger.spdlog_logger()->info("y");
    CHECK(f.last() == R"({"logger":"t","level":"info","msg":"y"})");
}

TEST_CASE("formatter: the header keys can be renamed", "[formatter]")
{
    auto opts = deterministic_options();
    opts.logger_key = "name";
    opts.level_key = "severity";
    const fixture f("t", opts);
    f.logger.warn("x");
    CHECK(f.last() == R"({"name":"t","severity":"warning","message":"x"})");
}

TEST_CASE("formatter: source.enabled writes the base name of the call site", "[formatter]")
{
    auto opts = deterministic_options();
    opts.source.enabled = true;
    const fixture f("t", opts);

    SPDLOG_LOGGER_INFO(f.logger.spdlog_logger(), "from a macro");
    REQUIRE(f.sink->lines.size() == 1);
    const std::string line = f.last();
    INFO(line);
    CHECK(line.find(R"("source":{"file":"test_formatter.cpp","line":)") != std::string::npos);
    CHECK(line.find(R"(,"function":)") != std::string::npos);
    CHECK(line.find(R"(,"message":"from a macro"})") != std::string::npos);
    CHECK(test_support::is_single_json_object(line));

    // Both kinds of path separator are removed, and a missing function becomes an empty string.
    const char *const path = "dir\\sub/file.cpp";
    f.logger.spdlog_logger()->log(spdlog::source_loc{path, 7, nullptr}, jspdlog::level::info, "x");
    const std::string expected =
        R"({"logger":"t","level":"info","source":{"file":"file.cpp","line":7,"function":""},"message":"x"})";
    CHECK(f.last() == expected);

    // A different file name is picked up after the cache was filled.
    f.logger.spdlog_logger()->log(spdlog::source_loc{"other.cpp", 8, "fn"}, jspdlog::level::info, "y");
    const std::string expected_other =
        R"({"logger":"t","level":"info","source":{"file":"other.cpp","line":8,"function":"fn"},"message":"y"})";
    CHECK(f.last() == expected_other);

    // A file name buffer reused with different text is read again.
    std::string reused = "first.cpp";
    f.logger.spdlog_logger()->log(spdlog::source_loc{reused.c_str(), 1, "f"}, jspdlog::level::info, "a");
    reused.replace(0, 5, "other");
    f.logger.spdlog_logger()->log(spdlog::source_loc{reused.c_str(), 2, "f"}, jspdlog::level::info, "b");
    CHECK(f.last().find(R"("file":"other.cpp","line":2)") != std::string::npos);

    // A json_logger call records its own call site.
    f.logger.info("z");
    CHECK(f.last().find(R"("source":{"file":"test_formatter.cpp","line":)") != std::string::npos);
    CHECK(f.last().find(R"(,"message":"z"})") != std::string::npos);
}

TEST_CASE("formatter: the call site keys rename the object members", "[formatter]")
{
    auto opts = deterministic_options();
    opts.source.enabled = true;
    opts.source.file = "f";
    opts.source.line = "l";
    opts.source.function = "fn";
    const fixture f("t", opts);
    f.logger.spdlog_logger()->log(spdlog::source_loc{"dir/a.cpp", 12, "run"}, jspdlog::level::info, "x");
    const std::string expected =
        R"({"logger":"t","level":"info","source":{"f":"a.cpp","l":12,"fn":"run"},"message":"x"})";
    CHECK(f.last() == expected);
}

TEST_CASE("formatter: source.flat writes the call site as fields of the line", "[formatter]")
{
    auto opts = deterministic_options();
    opts.source.enabled = true;
    opts.source.key = "unused";
    opts.source.flat = true;
    const fixture f("t", opts);
    f.logger.spdlog_logger()->log(spdlog::source_loc{"dir/a.cpp", 12, "run"}, jspdlog::level::info, "x");
    const std::string expected =
        R"({"logger":"t","level":"info","file":"a.cpp","line":12,"function":"run","message":"x"})";
    CHECK(f.last() == expected);

    // A call through json_logger records its own site, and bound fields follow the call site.
    f.logger.with({"k", 1}).info({"n", 2}, "y");
    const std::string line = f.last();
    CHECK(line.find(R"("level":"info","file":"test_formatter.cpp","line":)") != std::string::npos);
    CHECK(line.find(R"(,"k":1,"n":2,"message":"y"})") != std::string::npos);

    // The renamed keys, and a line without a call site.
    opts.source.file = "log.origin.file.name";
    opts.source.line = "log.origin.file.line";
    opts.source.function = "log.origin.function";
    const fixture g("t", opts);
    g.logger.spdlog_logger()->log(spdlog::source_loc{"a.cpp", 3, "fn"}, jspdlog::level::info, "x");
    const std::string renamed =
        R"({"logger":"t","level":"info","log.origin.file.name":"a.cpp","log.origin.file.line":3,)"
        R"("log.origin.function":"fn","message":"x"})";
    CHECK(g.last() == renamed);
    g.logger.spdlog_logger()->log(spdlog::source_loc{}, jspdlog::level::info, "y");
    CHECK(g.last() == R"({"logger":"t","level":"info","message":"y"})");

    opts.source.enabled = false;
    const fixture off("t", opts);
    off.logger.info("z");
    CHECK(off.last() == R"({"logger":"t","level":"info","message":"z"})");
}

TEST_CASE("formatter: default source_options with enabled set write a source object", "[formatter]")
{
    auto opts = test_support::deterministic_options();
    opts.source.enabled = true;
    const auto sink = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_logger logger("t", sink, opts);
    logger.info("x");
    CHECK(sink->last().find(R"("source":{"file":"test_formatter.cpp","line":)") != std::string::npos);
}

TEST_CASE("formatter: the ECS preset with the call site on writes three flat fields", "[formatter]")
{
    auto opts = jspdlog::presets::ecs();
    opts.source.enabled = true;
    opts.source.key = "ignored";
    const auto sink = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_logger logger("t", sink, opts);
    logger.info("x");
    const std::string line = sink->last();
    CHECK(line.find(R"("log.origin.file.name":"test_formatter.cpp","log.origin.file.line":)") != std::string::npos);
    CHECK(line.find(R"("log.origin.function":)") != std::string::npos);
    CHECK(line.find("ignored") == std::string::npos);
}

TEST_CASE("formatter: the call site is off by default", "[formatter]")
{
    const fixture f;
    SPDLOG_LOGGER_INFO(f.logger.spdlog_logger(), "x");
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"x"})");
}

TEST_CASE("formatter: timestamps are RFC 3339 with milliseconds", "[formatter]")
{
    auto opts = deterministic_options();
    opts.timestamp.key = "ts";

    SECTION("utc ends in Z")
    {
        opts.timestamp.time_type = spdlog::pattern_time_type::utc;
        jspdlog::json_formatter formatter(opts);
        const std::string line = format_payload(formatter, "x");
        INFO(line);
        // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
        const std::regex utc(R"re(^\{"ts":"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}Z",)re");
        CHECK(std::regex_search(line, utc));
    }
    SECTION("local time ends in an offset")
    {
        opts.timestamp.time_type = spdlog::pattern_time_type::local;
        jspdlog::json_formatter formatter(opts);
        const std::string line = format_payload(formatter, "x");
        INFO(line);
        // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
        const std::regex local(R"re(^\{"ts":"\d{4}-\d\d-\d\dT\d\d:\d\d:\d\d\.\d{3}[+-]\d\d:\d\d",)re");
        CHECK(std::regex_search(line, local));
    }
    SECTION("a known instant")
    {
        opts.timestamp.time_type = spdlog::pattern_time_type::utc;
        jspdlog::json_formatter formatter(opts);
        spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
        // 2026-05-13T08:00:00.007Z
        msg.time = spdlog::log_clock::time_point{std::chrono::seconds(1778659200) + std::chrono::milliseconds(7)};
        spdlog::memory_buf_t buf;
        formatter.format(msg, buf);
        CHECK(std::string(buf.data(), buf.size()).rfind(R"({"ts":"2026-05-13T08:00:00.007Z",)", 0) == 0);

        // The cached second is rebuilt when the second changes.
        msg.time += std::chrono::milliseconds(1993);
        buf.clear();
        formatter.format(msg, buf);
        CHECK(std::string(buf.data(), buf.size()).rfind(R"({"ts":"2026-05-13T08:00:02.000Z",)", 0) == 0);
    }
    SECTION("times before the epoch")
    {
        opts.timestamp.time_type = spdlog::pattern_time_type::utc;
        jspdlog::json_formatter formatter(opts);
        spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
        // 1969-12-31T23:59:59.250Z, whose second is -1.
        msg.time = spdlog::log_clock::time_point{-std::chrono::milliseconds(750)};
        spdlog::memory_buf_t buf;
        formatter.format(msg, buf);
        CHECK(std::string(buf.data(), buf.size()).rfind(R"({"ts":"1969-12-31T23:59:59.250Z",)", 0) == 0);
    }
}

TEST_CASE("formatter: process and thread are numbers", "[formatter]")
{
    auto opts = deterministic_options();
    opts.process_key = "pid";
    opts.thread_key = "tid";
    jspdlog::json_formatter formatter(opts);
    const std::string line = format_payload(formatter, "x");
    INFO(line);
    CHECK(
        std::regex_search(
            line, std::regex(R"re(^\{"logger":"name","level":"info","pid":\d+,"tid":\d+,"message":"x"\}\n$)re")
        )
    );
}

TEST_CASE("formatter: process is the id of the current process", "[formatter]")
{
    auto opts = no_header_options();
    opts.process_key = "pid";
    jspdlog::json_formatter formatter(opts);
    const auto expected = [](auto pid) {
        return R"({"pid":)" + std::to_string(pid) +
               R"(,"message":"x"})"
               "\n";
    };
    // Twice, so the second line comes from the cache.
    CHECK(format_payload(formatter, "x") == expected(spdlog::details::os::pid()));
    CHECK(format_payload(formatter, "x") == expected(spdlog::details::os::pid()));

#ifndef _WIN32
    // A forked child must not write the parent's cached id. The child reports through its exit status only.
    const pid_t child = ::fork();
    REQUIRE(child >= 0);
    if (child == 0)
    {
        const bool own = format_payload(formatter, "x") == expected(::getpid());
        ::_exit(own ? 0 : 1);
    }
    int status = 0;
    REQUIRE(::waitpid(child, &status, 0) == child);
    REQUIRE(WIFEXITED(status));
    CHECK(WEXITSTATUS(status) == 0);
    CHECK(format_payload(formatter, "x") == expected(::getpid()));
#endif
}

TEST_CASE("formatter: eol is appended", "[formatter]")
{
    auto opts = no_header_options();
    SECTION("explicit")
    {
        opts.eol = "\r\n";
        jspdlog::json_formatter formatter(opts);
        CHECK(format_payload(formatter, "x") == "{\"message\":\"x\"}\r\n");
    }
    SECTION("empty")
    {
        opts.eol = "";
        jspdlog::json_formatter formatter(opts);
        CHECK(format_payload(formatter, "x") == "{\"message\":\"x\"}");
    }
    SECTION("a line feed by default, on every platform")
    {
        CHECK(jspdlog::json_options{}.eol == "\n");
        jspdlog::json_formatter formatter(opts);
        CHECK(format_payload(formatter, "x") == "{\"message\":\"x\"}\n");
    }
}

namespace
{

// A payload of this process: the fields, the exception section and the message, which is a quoted string, or empty
// for a line without one.
std::string payload_of(const std::string &fields, const std::string &exception = {}, const std::string &message = {})
{
    static constexpr char HEX_DIGITS[] = "0123456789abcdef";
    const auto &token = jspdlog::detail::process_token();
    std::string payload(token.data(), token.size());
    payload += jspdlog::detail::PAYLOAD_VERSION;
    for (const std::size_t size : {fields.size(), exception.size()})
    {
        for (int shift = 28; shift >= 0; shift -= 4)
        {
            payload += HEX_DIGITS[(size >> static_cast<unsigned>(shift)) & 0xFU];
        }
    }
    return payload + fields + exception + message;
}

jspdlog::json_options renamed_exception_keys()
{
    jspdlog::json_options opts = no_header_options();
    opts.exception.key = "E";
    opts.exception.type = "T";
    opts.exception.message = "M";
    opts.exception.cause = "C";
    return opts;
}

} // namespace

TEST_CASE("formatter: clone keeps the options and the token", "[formatter]")
{
    const jspdlog::json_formatter formatter(no_header_options());
    const auto copy = formatter.clone();
    // The message views the payload, which therefore outlives it.
    const std::string payload = payload_of(",\"k\":1", {}, "\"m\"");
    const spdlog::details::log_msg msg("name", jspdlog::level::info, payload);
    spdlog::memory_buf_t buf;
    copy->format(msg, buf);
    CHECK(std::string(buf.data(), buf.size()) == "{\"k\":1,\"message\":\"m\"}\n");
}

TEST_CASE("formatter: a payload with fields but no message", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    CHECK(format_payload(formatter, payload_of(",\"k\":1")) == "{\"k\":1}\n");
    CHECK(format_payload(formatter, payload_of("")) == "{}\n");
}

TEST_CASE("formatter: the exception goes after the fields, under the keys of the sink", "[formatter]")
{
    jspdlog::json_formatter formatter(renamed_exception_keys());
    const std::string fields = R"(,"a":1,"b":2)";
    const std::string exception = R"("x""1""y""2""z"null)";
    const std::string object = R"("E":{"T":"x","M":"1","C":{"T":"y","M":"2","C":{"T":"z"}}})";

    SECTION("after the fields, before the message")
    {
        const std::string line = format_payload(formatter, payload_of(fields, exception, "\"m\""));
        CHECK(line == "{\"a\":1,\"b\":2," + object + ",\"message\":\"m\"}\n");
    }
    SECTION("without a message")
    {
        CHECK(
            format_payload(formatter, payload_of(fields, exception)) == "{" + fields.substr(1) + "," + object + "}\n"
        );
    }
    SECTION("alone")
    {
        CHECK(format_payload(formatter, payload_of("", exception)) == "{" + object + "}\n");
    }
    SECTION("a std::exception_ptr that holds nothing")
    {
        CHECK(format_payload(formatter, payload_of("", "null")) == "{\"E\":null}\n");
    }
    SECTION("no exception")
    {
        CHECK(format_payload(formatter, payload_of(fields)) == "{" + fields.substr(1) + "}\n");
    }
}

TEST_CASE("formatter: an exception section holds a limited number of causes", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    std::string pairs;
    for (int i = 0; i <= jspdlog::detail::MAX_EXCEPTION_DEPTH; ++i)
    {
        pairs += R"("t""m")";
    }
    const std::string written = format_payload(formatter, payload_of("", pairs));
    CHECK(written.rfind("{\"error\":{", 0) == 0);

    // One pair more than jspdlog writes makes the payload foreign.
    const std::string payload = payload_of("", pairs + R"("t""m")");
    std::string expected = R"({"message":)";
    jspdlog::detail::append_json_quoted(expected, payload);
    expected += "}\n";
    CHECK(format_payload(formatter, payload) == expected);
}

TEST_CASE("formatter: an exception section can carry a code and a category", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    const auto written = [&](const std::string &section) { return format_payload(formatter, payload_of("", section)); };

    CHECK(
        written(R"("t""m"7"c")") == R"({"error":{"type":"t","message":"m","code":7,"category":"c"}})"
                                    "\n"
    );
    // A code on every exception of a chain, a cause without one, and the extremes of an int.
    CHECK(
        written(R"("a""b"-1"c""d"null"e""f"0"")") ==
        R"({"error":{"type":"a","message":"b","code":-1,"category":"c","cause":{"type":"d","cause":)"
        R"({"type":"e","message":"f","code":0,"category":""}}}})"
        "\n"
    );
    CHECK(
        written(R"("t""m"2147483647"c""u""v"-2147483648"d")") ==
        R"({"error":{"type":"t","message":"m","code":2147483647,"category":"c","cause":)"
        R"({"type":"u","message":"v","code":-2147483648,"category":"d"}}})"
        "\n"
    );

    // The keys of the sink name the two members.
    auto opts = renamed_exception_keys();
    opts.exception.code = "N";
    opts.exception.category = "D";
    jspdlog::json_formatter renamed(opts);
    CHECK(
        format_payload(renamed, payload_of("", R"("t""m"7"c")")) == R"({"E":{"T":"t","M":"m","N":7,"D":"c"}})"
                                                                    "\n"
    );
}

TEST_CASE("formatter: a code that does not follow the grammar makes the payload foreign", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    for (const std::string section : {
             R"("t""m"7)",              // a code without a category
             R"("t""m"7"c)",            // a category that is cut short
             R"("t""m"7"c"1)",          // a code of the next exception without anything else
             R"("t""m""c")",            // a category without a code
             R"("t"null7"c")",          // a code after a null message
             R"("t"null"c")",           // a category after a null message
             R"("t""m"+1"c")",          // a plus sign
             R"("t""m"01"c")",          // a leading zero
             R"("t""m"-01"c")",         // a leading zero after the sign
             R"("t""m"-0"c")",          // a negative zero
             R"("t""m"-"c")",           // a sign alone
             R"("t""m"2147483648"c")",  // beyond int
             R"("t""m"-2147483649"c")", // below int
             R"("t""m"99999999999999999999"c")",
             R"("t""m"1.5"c")", // not an integer
             R"("t""m"1e3"c")",
             R"("t""m"7null)",    // the category must be a string
             R"("t""m"7"c"7"d")", // two codes
         })
    {
        const std::string payload = payload_of("", section);
        std::string expected = R"({"message":)";
        jspdlog::detail::append_json_quoted(expected, payload);
        expected += "}\n";
        INFO(section);
        CHECK(format_payload(formatter, payload) == expected);
    }
}

TEST_CASE("formatter: a section with the most causes and a code on each", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    std::string section;
    for (int i = 0; i <= jspdlog::detail::MAX_EXCEPTION_DEPTH; ++i)
    {
        section += R"("t""m"-5"c")";
    }
    CHECK(
        format_payload(formatter, payload_of("", section))
            .rfind(R"({"error":{"type":"t","message":"m","code":-5)", 0) == 0
    );

    const std::string payload = payload_of("", section + R"("t""m"-5"c")");
    std::string expected = R"({"message":)";
    jspdlog::detail::append_json_quoted(expected, payload);
    expected += "}\n";
    CHECK(format_payload(formatter, payload) == expected);
}

TEST_CASE("formatter: a payload whose sizes do not add up is foreign", "[formatter]")
{
    jspdlog::json_formatter formatter(no_header_options());
    const std::string good = payload_of(",\"a\":1", R"("t""m")", "\"x\"");
    CHECK(format_payload(formatter, good).rfind("{\"a\":1,", 0) == 0);
    // Each of the two sizes, one more and one less than the truth.
    for (std::size_t size = 0; size < 2; ++size)
    {
        for (const int change : {1, -1})
        {
            std::string payload = good;
            const std::size_t last = jspdlog::detail::TOKEN_SIZE + (size * 8) + 8;
            payload[last] = static_cast<char>(payload[last] + change);
            std::string expected = R"({"message":)";
            jspdlog::detail::append_json_quoted(expected, payload);
            expected += "}\n";
            INFO("size " << size << ", change " << change);
            CHECK(format_payload(formatter, payload) == expected);
        }
    }
}

TEST_CASE("formatter: damaged fields with the real token do not break the formatter", "[formatter]")
{
    // Only corrupted memory or a fuzzer gives these. The line need not be valid JSON, but every byte is accounted for.
    jspdlog::json_formatter formatter(renamed_exception_keys());
    for (const std::string fields :
         {",", ",\"", ",\"a", ",\"a\"", ",\"a\":", R"(,"a":"b)", R"(,"a":"b\)", R"(,"a":[{"b":1)", ",\x01"})
    {
        CHECK(format_payload(formatter, payload_of(fields)) == "{" + fields.substr(1) + "}\n");
    }
}

TEST_CASE("formatter: reserved_keys lists the keys of a line in its order", "[formatter]")
{
    using keys = std::vector<std::string>;
    using jspdlog::reserved_keys;
    jspdlog::json_options opts;
    CHECK(reserved_keys(opts) == keys{"timestamp", "logger", "level", "process", "thread", "message"});

    SECTION("the source object, whose members are not keys of the line")
    {
        opts.severity_key = "severity";
        opts.source.enabled = true;
        opts.source.key = "src";
        const keys expected{"timestamp", "logger", "level", "severity", "process", "thread", "src", "message"};
        CHECK(reserved_keys(opts) == expected);
    }
    SECTION("the flat call site, which does not use source.key")
    {
        opts.source.enabled = true;
        opts.source.key = "src";
        opts.source.flat = true;
        const keys flat{"timestamp", "logger", "level", "process", "thread", "file", "line", "function", "message"};
        CHECK(reserved_keys(opts) == flat);
        opts.source.enabled = false; // the call site is off
        CHECK(reserved_keys(opts) == keys{"timestamp", "logger", "level", "process", "thread", "message"});
    }
    SECTION("keys left out")
    {
        opts.timestamp.key = std::nullopt;
        opts.logger_key = std::nullopt;
        opts.level_key = std::nullopt;
        opts.process_key = std::nullopt;
        opts.thread_key = std::nullopt;
        CHECK(reserved_keys(opts) == keys{"message"});
    }
    SECTION("keys outside ASCII are written, and listed, as they are given")
    {
        const std::string thread = "gr\xC3\xB6\xC3\x9F"
                                   "e";
        opts.thread_key = thread;
        CHECK(reserved_keys(opts) == keys{"timestamp", "logger", "level", "process", thread, "message"});
        const jspdlog::fields clashing{thread, 1};
        CHECK(clashing.contains(reserved_keys(opts)[4]));
    }
}

TEST_CASE("formatter: a line longer than max_line_size is written in short form", "[formatter]")
{
    auto opts = deterministic_options();
    opts.max_line_size = 80;
    const fixture f("t", opts);

    SECTION("a short line is untouched")
    {
        f.logger.info({"a", 1}, "short");
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"message":"short"})");
    }
    SECTION("a line of exactly the limit is untouched, and one byte more is not")
    {
        // The line without its message text is 42 bytes, and the terminator does not count.
        f.logger.info(std::string(38, 'x'));
        const std::string whole = R"({"logger":"t","level":"info","message":")" + std::string(38, 'x') + R"("})";
        CHECK(f.last() == whole);
        CHECK(f.last().size() == 80U);
        f.logger.info(std::string(39, 'x'));
        const std::string cut =
            R"({"logger":"t","level":"info","truncated":81,"message":")" + std::string(23, 'x') + R"("})";
        CHECK(f.last() == cut);
    }
    SECTION("a field that does not fit goes, the others stay")
    {
        f.logger.info({"a", 1, "big", std::string(200, 'x')}, "m");
        CHECK(f.last() == R"({"logger":"t","level":"info","truncated":258,"a":1,"message":"m"})");
    }
    SECTION("a field after one that did not fit is kept")
    {
        f.logger.info({"big", std::string(200, 'x'), "b", 2}, "m");
        CHECK(f.last() == R"({"logger":"t","level":"info","truncated":258,"b":2,"message":"m"})");
    }
    SECTION("a long message is cut to fit exactly")
    {
        f.logger.info(std::string(100, 'x'));
        const std::string expected =
            R"({"logger":"t","level":"info","truncated":142,"message":")" + std::string(22, 'x') + R"("})";
        CHECK(f.last() == expected);
        CHECK(f.last().size() == 80U);
    }
    SECTION("a message is cut at a character boundary")
    {
        std::string text = "a";
        for (int i = 0; i < 50; ++i)
        {
            text += "\xC3\xA9";
        }
        f.logger.info(text);
        std::string kept = "a";
        for (int i = 0; i < 10; ++i)
        {
            kept += "\xC3\xA9";
        }
        CHECK(f.last() == R"({"logger":"t","level":"info","truncated":143,"message":")" + kept + R"("})");
    }
    SECTION("a character of three or four bytes is not split")
    {
        for (const std::string character : {"\xE2\x82\xAC", "\xF0\x9F\x98\x80"})
        {
            std::string text;
            for (int i = 0; i < 40; ++i)
            {
                text += character;
            }
            f.logger.info(text);
            // 22 bytes are left between the quotes of the message.
            std::string kept;
            while (kept.size() + character.size() <= 22U)
            {
                kept += character;
            }
            const std::string end = R"(,"message":")" + kept + R"("})";
            REQUIRE(f.last().size() >= end.size());
            CHECK(f.last().substr(f.last().size() - end.size()) == end);
        }
    }
    SECTION("a message is cut between escape sequences")
    {
        f.logger.info(std::string(30, '\n'));
        std::string kept;
        for (int i = 0; i < 11; ++i)
        {
            kept += "\\n";
        }
        CHECK(f.last() == R"({"logger":"t","level":"info","truncated":102,"message":")" + kept + R"("})");
    }
    SECTION("an escape sequence of six bytes is not split")
    {
        f.logger.info(std::string(20, '\x01'));
        std::string kept;
        for (int i = 0; i < 3; ++i)
        {
            kept += "\\u0001";
        }
        CHECK(f.last() == R"({"logger":"t","level":"info","truncated":162,"message":")" + kept + R"("})");
    }
    SECTION("a payload from outside jspdlog is cut like a message")
    {
        f.logger.spdlog_logger()->info(std::string(100, 'y'));
        CHECK(f.last().size() == 80U);
        CHECK(f.last().rfind(R"({"logger":"t","level":"info","truncated":142,"message":"yyy)", 0) == 0);
    }
}

TEST_CASE("formatter: only the line is cut, not what the buffer already holds", "[formatter]")
{
    auto opts = deterministic_options();
    opts.max_line_size = 60;
    jspdlog::json_formatter formatter(opts);
    const std::string text(100, 'x');
    const spdlog::details::log_msg msg("t", jspdlog::level::info, text);
    spdlog::memory_buf_t buf;
    formatter.format(msg, buf);
    const std::string line(buf.data(), buf.size());
    CHECK(line.size() == 61U); // the limit and the line feed
    formatter.format(msg, buf);
    CHECK(std::string(buf.data(), buf.size()) == line + line);
}

TEST_CASE("formatter: a cut line without header fields starts with the marker", "[formatter]")
{
    jspdlog::json_options opts = deterministic_options();
    opts.logger_key = std::nullopt;
    opts.level_key = std::nullopt;
    opts.max_line_size = 40;
    const fixture f("t", opts);
    f.logger.info({"a", 1, "big", std::string(200, 'x')}, "m");
    CHECK(f.last() == R"({"truncated":230,"a":1,"message":"m"})");
}

TEST_CASE("formatter: a cut line without a message keeps the fields that fit", "[formatter]")
{
    auto opts = no_header_options();
    opts.max_line_size = 30;
    jspdlog::json_formatter formatter(opts);
    const std::string fields = R"(,"a":1,"big":")" + std::string(50, 'x') + "\"";
    CHECK(format_payload(formatter, payload_of(fields)) == "{\"truncated\":66,\"a\":1}\n");
}

TEST_CASE("formatter: a cut line is valid and within every limit that holds the header", "[formatter]")
{
    const std::string header_only = R"({"logger":"t","level":"error","truncated":)";
    for (std::size_t limit = 0; limit <= 260; ++limit)
    {
        auto opts = deterministic_options();
        opts.max_line_size = limit;
        const fixture f("t", opts);
        f.logger.error(
            std::runtime_error("bo\"om"),
            {"n", 1, "s", "a\nb\xC3\xA9", "list", std::vector<int>{1, 2, 3}},
            "tab\t quote\" euro \xE2\x82\xAC control \x01 and some more text to cut"
        );
        const std::string line = f.last();
        INFO("limit " << limit << ": " << line);
        CHECK(test_support::is_single_json_object(line));
        // Without room for anything else, the line is the header and the marker, with a size of three digits.
        CHECK((line.size() <= limit || (line.rfind(header_only, 0) == 0 && line.size() == header_only.size() + 4)));
    }
}

TEST_CASE("formatter: the exception of a call is kept before the fields when the line is cut", "[formatter]")
{
    auto opts = deterministic_options();
    opts.max_line_size = 120;
    const fixture f("t", opts);
    f.logger.error(std::runtime_error("boom"), {"big", std::string(200, 'x')}, "failed");
    CHECK(
        f.last() == R"({"logger":"t","level":"error","truncated":313,)"
                    R"("error":{"type":"std::runtime_error","message":"boom"},"message":"failed"})"
    );
}

TEST_CASE("formatter: a limit below the header keeps the header and the marker", "[formatter]")
{
    auto opts = deterministic_options();
    opts.max_line_size = 10;
    const fixture f("t", opts);
    f.logger.info({"a", 1}, "message");
    CHECK(f.last() == R"({"logger":"t","level":"info","truncated":55})");
}

TEST_CASE("formatter: the truncated key is reserved and checked when a limit is set", "[formatter]")
{
    auto opts = deterministic_options();
    CHECK(jspdlog::reserved_keys(opts) == std::vector<std::string>{"logger", "level", "message"});
    opts.max_line_size = 100;
    CHECK(jspdlog::reserved_keys(opts) == std::vector<std::string>{"logger", "level", "truncated", "message"});
    opts.truncated_key = "message";
    CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
    opts.truncated_key = "cut\"";
    CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
    opts.truncated_key = "version";
    opts.static_fields = {"version", 1};
    CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
    opts.max_line_size = std::nullopt; // without a limit the key is not used
    CHECK_NOTHROW(jspdlog::json_formatter(opts));
}

TEST_CASE("formatter: a key of the options that escaping would change is rejected", "[formatter]")
{
    const auto rejected = [](const jspdlog::json_options &o) {
        CHECK_THROWS_AS(jspdlog::json_formatter(o), std::invalid_argument);
    };
    auto o = deterministic_options();
    o.level_key = "le\"vel";
    rejected(o);
    o = deterministic_options();
    o.message_key = "msg\xFF";
    rejected(o);
    o = deterministic_options();
    o.exception.type = "t\\";
    rejected(o);
    o = deterministic_options();
    o.exception.code = "c\"";
    rejected(o);
    o = deterministic_options();
    o.exception.category = "c\xFF";
    rejected(o);
    o = deterministic_options();
    o.source.file = "f\n";
    rejected(o);
    // A static field key is a key of a fields object, so it is rejected when it is inserted.
    o = deterministic_options();
    CHECK_THROWS_AS((o.static_fields = {"s\"", 1}), std::invalid_argument);
    CHECK_THROWS_AS((o.static_fields = {"s\xFE", 1}), std::invalid_argument);

    // Valid UTF-8 outside ASCII is written as it is.
    o.message_key = "zpr\xC3\xA1va";
    o.static_fields = {"zpr\xC3\xA1vy", 1};
    CHECK_NOTHROW(jspdlog::json_formatter(o));
}

TEST_CASE("formatter: static fields are in every line, after the header fields", "[formatter]")
{
    auto opts = deterministic_options();
    opts.static_fields = {"service.name", "checkout", "replicas", 3};
    const std::string static_text = R"("service.name":"checkout","replicas":3)";
    const fixture f("t", opts);

    SECTION("a json_logger, with and without fields and a message")
    {
        f.logger.info("x");
        CHECK(f.last() == R"({"logger":"t","level":"info",)" + static_text + R"(,"message":"x"})");
        f.logger.info({"k", 1});
        CHECK(f.last() == R"({"logger":"t","level":"info",)" + static_text + R"(,"k":1})");
    }
    SECTION("before the bound fields, the fields of the call and the exception")
    {
        f.logger.with({"bound", 1}).error(std::runtime_error("boom"), {"call", 2}, "x");
        CHECK(
            f.last() == R"({"logger":"t","level":"error",)" + static_text +
                            R"(,"bound":1,"call":2,"error":{"type":"std::runtime_error","message":"boom"},)"
                            R"("message":"x"})"
        );
    }
    SECTION("after the call site")
    {
        opts.source.enabled = true;
        opts.source.key = "src";
        const fixture with_source("t", opts);
        with_source.logger.at(jspdlog::call_site::of("a.cpp", 3, "f")).info("x");
        CHECK(
            with_source.last() == R"({"logger":"t","level":"info","src":{"file":"a.cpp","line":3,"function":"f"},)" +
                                      static_text + R"(,"message":"x"})"
        );
    }
    SECTION("a plain spdlog logger with an installed formatter")
    {
        const auto sink = std::make_shared<test_support::capture_sink>();
        const auto logger = test_support::make_plain_logger("plain", sink, opts);
        logger->info("x");
        CHECK(sink->last() == R"({"logger":"plain","level":"info",)" + static_text + R"(,"message":"x"})");
    }
    SECTION("an error report")
    {
        const auto sink = std::make_shared<test_support::capture_sink>();
        jspdlog::install_json_formatter(*sink, opts);
        jspdlog::error_report_options report;
        report.sink = sink;
        jspdlog::error_handler("t", report)("failed");
        CHECK(sink->last() == R"({"logger":"t","level":"error",)" + static_text + R"(,"message":"failed"})");
    }
    SECTION("a clone of the formatter")
    {
        const jspdlog::json_formatter formatter(opts);
        const auto copy = formatter.clone();
        const spdlog::details::log_msg msg("t", jspdlog::level::info, "x");
        spdlog::memory_buf_t buf;
        copy->format(msg, buf);
        CHECK(
            std::string(buf.data(), buf.size()) ==
            R"({"logger":"t","level":"info",)" + static_text + R"(,"message":"x"})" + "\n"
        );
    }
}

TEST_CASE("formatter: static fields alone start the line", "[formatter]")
{
    auto opts = no_header_options();
    opts.static_fields = {"a", 1};
    jspdlog::json_formatter formatter(opts);
    CHECK(format_payload(formatter, "x") == "{\"a\":1,\"message\":\"x\"}\n");
    CHECK(format_payload(formatter, payload_of(",\"b\":2")) == "{\"a\":1,\"b\":2}\n");
    CHECK(format_payload(formatter, payload_of("")) == "{\"a\":1}\n");
}

TEST_CASE("formatter: an exception as a static value has the fixed keys", "[formatter]")
{
    auto opts = deterministic_options();
    opts.exception.type = "kind";
    opts.exception.message = "text";
    opts.static_fields = {"started_after", std::runtime_error("crash"), "nested", fields{"e", std::runtime_error("x")}};
    const fixture f("t", opts);
    f.logger.info("x");
    const std::string expected = std::string(R"({"logger":"t","level":"info",)") +
                                 R"("started_after":{"type":"std::runtime_error","message":"crash"},)"
                                 R"("nested":{"e":{"type":"std::runtime_error","message":"x"}},"message":"x"})";
    CHECK(f.last() == expected);
}

TEST_CASE("formatter: a static field with a key of the line throws", "[formatter]")
{
    auto opts = deterministic_options();
    opts.source.enabled = true;
    opts.source.key = "src";
    for (const char *key : {"logger", "level", "src", "message", "error"})
    {
        INFO(key);
        opts.static_fields.clear();
        opts.static_fields.insert(key, 1);
        CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
    }
    // Keys that are off, and the members of the call site object and of an exception object, are free.
    opts.static_fields = {"timestamp", 1, "file", 2, "type", 3};
    CHECK_NOTHROW(jspdlog::json_formatter(opts));
    // With source.flat the three call site keys are keys of the line, and source.key is not.
    opts.source.flat = true;
    CHECK_THROWS_AS(jspdlog::json_formatter(opts), std::invalid_argument);
    opts.static_fields = {"src", 1};
    CHECK_NOTHROW(jspdlog::json_formatter(opts));
}

TEST_CASE("formatter: reserved_keys lists the keys of the static fields", "[formatter]")
{
    auto opts = deterministic_options();
    opts.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
    const std::vector<std::string> expected{"logger", "level", "ecs.version", "service.name", "message"};
    CHECK(jspdlog::reserved_keys(opts) == expected);
    CHECK(jspdlog::presets::ecs().static_fields.empty());
    CHECK(jspdlog::presets::gcp().static_fields.empty());
    CHECK(jspdlog::presets::datadog().static_fields.empty());
    CHECK(jspdlog::presets::otel().static_fields.empty());
}

TEST_CASE("formatter: reserved_keys of every preset", "[formatter]")
{
    using keys = std::vector<std::string>;
    using jspdlog::reserved_keys;

    auto ecs = jspdlog::presets::ecs();
    const keys ecs_plain{"@timestamp", "log.logger", "log.level", "process.pid", "process.thread.id", "message"};
    CHECK(reserved_keys(ecs) == ecs_plain);
    ecs.source.enabled = true;
    const keys ecs_source{
        "@timestamp",
        "log.logger",
        "log.level",
        "process.pid",
        "process.thread.id",
        "log.origin.file.name",
        "log.origin.file.line",
        "log.origin.function",
        "message",
    };
    CHECK(reserved_keys(ecs) == ecs_source);

    auto gcp = jspdlog::presets::gcp();
    CHECK(reserved_keys(gcp) == keys{"time", "logger", "severity", "process", "thread", "message"});
    gcp.source.enabled = true;
    gcp.source.key = "logging.googleapis.com/sourceLocation";
    const keys gcp_source{
        "time",
        "logger",
        "severity",
        "process",
        "thread",
        "logging.googleapis.com/sourceLocation",
        "message",
    };
    CHECK(reserved_keys(gcp) == gcp_source);

    auto datadog = jspdlog::presets::datadog();
    CHECK(reserved_keys(datadog) == keys{"timestamp", "logger.name", "status", "message"});
    datadog.source.enabled = true;
    const keys datadog_source{"timestamp", "logger.name", "status", "source", "message"};
    CHECK(reserved_keys(datadog) == datadog_source);

    auto otel = jspdlog::presets::otel();
    const keys otel_plain{
        "timestamp",
        "logger",
        "severity_text",
        "severity_number",
        "process.pid",
        "thread.id",
        "body",
    };
    CHECK(reserved_keys(otel) == otel_plain);
    otel.source.enabled = true;
    const keys otel_source{
        "timestamp",
        "logger",
        "severity_text",
        "severity_number",
        "process.pid",
        "thread.id",
        "code.file.path",
        "code.line.number",
        "code.function.name",
        "body",
    };
    CHECK(reserved_keys(otel) == otel_source);
}

TEST_CASE("formatter: the field scanner reads whole fields and stops at anything else", "[formatter]")
{
    jspdlog::detail::field_entry entry;
    SECTION("what jspdlog writes, raw JSON with white space included")
    {
        const std::string fields = R"(,"a":1,"b":",}","c": {"d":[1,"]"]} ,"E":{})";
        std::string_view rest = fields;
        std::vector<std::string> keys;
        while (jspdlog::detail::next_field(rest, entry))
        {
            keys.emplace_back(entry.key);
        }
        CHECK(rest.empty());
        const std::vector<std::string> expected{R"("a")", R"("b")", R"("c")", R"("E")"};
        CHECK(keys == expected);
    }
    SECTION("anything else leaves the text as it was")
    {
        for (const std::string_view bad : {
                 "",
                 ",",
                 R"("a":1)",
                 ",a:1",
                 ",\x01",
                 R"(,"a)",
                 R"(,"a")",
                 R"(,"a"1)",
                 R"(,"a":)",
                 R"(,"a":,)",
                 R"(,"a":   )",
                 R"(,"a":"b)",
                 R"(,"a":"b"c)",
                 R"(,"a":1})",
                 R"(,"a":[1)",
                 R"(,"a":{"b":")",
             })
        {
            std::string_view rest = bad;
            INFO(std::string{bad});
            CHECK_FALSE(jspdlog::detail::next_field(rest, entry));
            CHECK(std::string{rest} == std::string{bad});
        }
    }
}

namespace
{

// The line the formatter writes for a message at the given time, with only the timestamp header.
std::string format_at(jspdlog::json_options opts, spdlog::log_clock::time_point time)
{
    opts.logger_key = std::nullopt;
    opts.level_key = std::nullopt;
    opts.timestamp.key = "ts";
    opts.timestamp.time_type = spdlog::pattern_time_type::utc;
    jspdlog::json_formatter formatter(opts);
    spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
    msg.time = time;
    spdlog::memory_buf_t buf;
    formatter.format(msg, buf);
    const std::string line(buf.data(), buf.size());
    // The payload "x" is not from a json_logger, so the line also holds the message. Keep the header part only.
    const auto cut = line.find(",\"message\"");
    return line.substr(0, cut) + "}\n";
}

// The nanoseconds of the second that a time point falls in, found without the formatter's arithmetic.
long long nanos_of_second(spdlog::log_clock::time_point time)
{
    constexpr long long NANOS_PER_SECOND = 1'000'000'000;
    const long long nanos =
        std::chrono::duration_cast<std::chrono::nanoseconds>(time.time_since_epoch()).count() % NANOS_PER_SECOND;
    return nanos < 0 ? nanos + NANOS_PER_SECOND : nanos;
}

// The nanoseconds as nine decimal digits, cut to the first digits.
std::string fraction(long long nanos, std::size_t digits)
{
    std::string text = std::to_string(nanos);
    text.insert(0, 9 - text.size(), '0');
    return text.substr(0, digits);
}

// 2026-05-13T08:00:00Z plus 123456789 ns, cut to the resolution of the clock.
spdlog::log_clock::time_point known_time()
{
    const auto offset = std::chrono::seconds(1778659200) + std::chrono::nanoseconds(123456789);
    return spdlog::log_clock::time_point{std::chrono::duration_cast<spdlog::log_clock::duration>(offset)};
}

} // namespace

TEST_CASE("formatter: level names default to the names of spdlog", "[formatter]")
{
    const fixture f;
    f.logger.warn("w");
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"w"})");

    // Every level, through the function that spdlog's own formatters use, so SPDLOG_LEVEL_NAMES keeps working.
    for (int i = 0; i < static_cast<int>(jspdlog::level::off); ++i)
    {
        const auto lvl = static_cast<jspdlog::level>(i);
        f.logger.log(lvl, "x");
        const std::string expected = std::string(R"({"logger":"t","level":")") +
                                     std::string(jspdlog::detail::level_name(lvl)) + R"(","message":"x"})";
        CHECK(f.last() == expected);
    }
}

TEST_CASE("formatter: level_names replaces the names", "[formatter]")
{
    auto opts = deterministic_options();
    opts.level_names = {{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "OFF"}};
    const fixture f("t", opts);

    f.logger.log(jspdlog::level::trace, "a");
    CHECK(f.last() == R"({"logger":"t","level":"TRACE","message":"a"})");
    f.logger.warn("b");
    CHECK(f.last() == R"({"logger":"t","level":"WARN","message":"b"})");
    f.logger.critical("c");
    CHECK(f.last() == R"({"logger":"t","level":"FATAL","message":"c"})");
    f.logger.spdlog_logger()->error("d");
    CHECK(f.last() == R"({"logger":"t","level":"ERROR","message":"d"})");
}

TEST_CASE("formatter: level names are escaped", "[formatter]")
{
    auto opts = deterministic_options();
    opts.level_names = {{"t\"", "d", "i", "w", "e", "c", "o"}};
    const fixture f("t", opts);
    f.logger.log(jspdlog::level::trace, "a");
    // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
    const std::string expected = R"({"logger":"t","level":"t\"","message":"a"})";
    CHECK(f.last() == expected);
}

TEST_CASE("formatter: severity_key writes a number after the level", "[formatter]")
{
    auto opts = deterministic_options();
    opts.severity_key = "severity";
    SECTION("default numbers")
    {
        const fixture f("t", opts);
        f.logger.log(jspdlog::level::trace, "a");
        CHECK(f.last() == R"({"logger":"t","level":"trace","severity":1,"message":"a"})");
        f.logger.debug("a");
        CHECK(f.last() == R"({"logger":"t","level":"debug","severity":5,"message":"a"})");
        f.logger.info("a");
        CHECK(f.last() == R"({"logger":"t","level":"info","severity":9,"message":"a"})");
        f.logger.warn("a");
        CHECK(f.last() == R"({"logger":"t","level":"warning","severity":13,"message":"a"})");
        f.logger.error("a");
        CHECK(f.last() == R"({"logger":"t","level":"error","severity":17,"message":"a"})");
        f.logger.critical("a");
        CHECK(f.last() == R"({"logger":"t","level":"critical","severity":21,"message":"a"})");
    }
    SECTION("custom numbers and names")
    {
        opts.severity_numbers = {0, 10, 20, 30, 40, 50, -1};
        opts.level_names = {{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "OFF"}};
        const fixture f("t", opts);
        f.logger.warn("a");
        CHECK(f.last() == R"({"logger":"t","level":"WARN","severity":30,"message":"a"})");
        f.logger.log(jspdlog::level::trace, "a");
        CHECK(f.last() == R"({"logger":"t","level":"TRACE","severity":0,"message":"a"})");
    }
    SECTION("without the level key")
    {
        opts.level_key = std::nullopt;
        const fixture f("t", opts);
        f.logger.info({"k", 1}, "a");
        CHECK(f.last() == R"({"logger":"t","severity":9,"k":1,"message":"a"})");
    }
    SECTION("between the level and the process")
    {
        opts.process_key = "pid";
        opts.timestamp.key = "ts";
        jspdlog::json_formatter formatter(opts);
        const std::string line = format_payload(formatter, "x");
        INFO(line);
        // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
        const std::regex order(R"re(^\{"ts":"[^"]*","logger":"name","level":"info","severity":9,"pid":\d+,)re");
        CHECK(std::regex_search(line, order));
    }
    SECTION("off by default")
    {
        const fixture f;
        f.logger.info("a");
        CHECK(f.last().find("severity") == std::string::npos);
    }
}

TEST_CASE("formatter: the timestamp formats", "[formatter]")
{
    const auto time = known_time();
    const long long nanos = nanos_of_second(time);
    auto opts = deterministic_options();

    SECTION("milliseconds, the default")
    {
        const std::string expected = R"({"ts":"2026-05-13T08:00:00.)" + fraction(nanos, 3) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
        CHECK(fraction(nanos, 3) == "123");
    }
    SECTION("microseconds")
    {
        opts.timestamp.format = jspdlog::timestamp_format::rfc3339_micros;
        const std::string expected = R"({"ts":"2026-05-13T08:00:00.)" + fraction(nanos, 6) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
        CHECK(fraction(nanos, 6) == "123456");
    }
    SECTION("nanoseconds")
    {
        opts.timestamp.format = jspdlog::timestamp_format::rfc3339_nanos;
        const std::string expected = R"({"ts":"2026-05-13T08:00:00.)" + fraction(nanos, 9) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
        // The clock cuts the digits it cannot count: 123456789 with 1 ns, 123456700 with 100 ns, 123456000 with 1 us.
        CHECK(fraction(nanos, 6) == "123456");
    }
    SECTION("epoch milliseconds are a number")
    {
        opts.timestamp.format = jspdlog::timestamp_format::epoch_millis;
        const auto millis = std::chrono::duration_cast<std::chrono::milliseconds>(time.time_since_epoch()).count();
        CHECK(millis == 1778659200123);
        CHECK(format_at(opts, time) == "{\"ts\":" + std::to_string(millis) + "}\n");
    }
    SECTION("epoch milliseconds ignore the time type")
    {
        opts.timestamp.format = jspdlog::timestamp_format::epoch_millis;
        opts.timestamp.key = "ts";
        opts.timestamp.time_type = spdlog::pattern_time_type::local;
        jspdlog::json_formatter formatter(opts);
        spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
        msg.time = time;
        spdlog::memory_buf_t buf;
        formatter.format(msg, buf);
        const std::string line(buf.data(), buf.size());
        CHECK(line.rfind("{\"ts\":1778659200123,", 0) == 0);
    }
    SECTION("the cached second is rebuilt, and the fraction changes within a second")
    {
        opts.timestamp.format = jspdlog::timestamp_format::rfc3339_micros;
        opts.timestamp.key = "ts";
        opts.timestamp.time_type = spdlog::pattern_time_type::utc;
        jspdlog::json_formatter formatter(opts);
        spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
        spdlog::memory_buf_t buf;
        msg.time = spdlog::log_clock::time_point{std::chrono::seconds(1778659200) + std::chrono::microseconds(5)};
        formatter.format(msg, buf);
        CHECK(std::string(buf.data(), buf.size()).rfind(R"({"ts":"2026-05-13T08:00:00.000005Z",)", 0) == 0);
        msg.time = spdlog::log_clock::time_point{std::chrono::seconds(1778659201) + std::chrono::microseconds(999999)};
        buf.clear();
        formatter.format(msg, buf);
        CHECK(std::string(buf.data(), buf.size()).rfind(R"({"ts":"2026-05-13T08:00:01.999999Z",)", 0) == 0);
    }
}

TEST_CASE("formatter: times before the epoch round down", "[formatter]")
{
    // -750.123456 ms is 249.876544 ms into 1969-12-31T23:59:59, and -751 as a floor in milliseconds.
    const spdlog::log_clock::time_point time{
        std::chrono::duration_cast<spdlog::log_clock::duration>(-std::chrono::nanoseconds(750'123'456))
    };
    auto opts = deterministic_options();

    SECTION("epoch milliseconds")
    {
        opts.timestamp.format = jspdlog::timestamp_format::epoch_millis;
        CHECK(format_at(opts, time) == "{\"ts\":-751}\n");
    }
    const long long nanos = nanos_of_second(time);
    SECTION("milliseconds")
    {
        const std::string expected = R"({"ts":"1969-12-31T23:59:59.)" + fraction(nanos, 3) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
        CHECK(fraction(nanos, 3) == "249");
    }
    SECTION("microseconds")
    {
        opts.timestamp.format = jspdlog::timestamp_format::rfc3339_micros;
        const std::string expected = R"({"ts":"1969-12-31T23:59:59.)" + fraction(nanos, 6) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
        CHECK((fraction(nanos, 6) == "249876" || fraction(nanos, 6) == "249877")); // 1 us clocks truncate toward zero
    }
    SECTION("nanoseconds")
    {
        opts.timestamp.format = jspdlog::timestamp_format::rfc3339_nanos;
        const std::string expected = R"({"ts":"1969-12-31T23:59:59.)" + fraction(nanos, 9) + "Z\"}\n";
        CHECK(format_at(opts, time) == expected);
    }
}

TEST_CASE("formatter: break_down covers RFC 3339 and nothing else", "[formatter]")
{
    constexpr long long LAST_SECOND = 253402300799;  // 9999-12-31T23:59:59Z
    constexpr long long FIRST_SECOND = -62167219200; // 0000-01-01T00:00:00Z
    jspdlog::detail::broken_down parts;

    CHECK(jspdlog::detail::break_down(LAST_SECOND, false, parts));
    CHECK((parts.year == 9999 && parts.month == 12 && parts.day == 31));
    CHECK((parts.hour == 23 && parts.minute == 59 && parts.second == 59 && parts.utc));
    CHECK_FALSE(jspdlog::detail::break_down(LAST_SECOND + 1, false, parts));

    CHECK(jspdlog::detail::break_down(FIRST_SECOND, false, parts));
    CHECK((parts.year == 0 && parts.month == 1 && parts.day == 1 && parts.hour == 0));
    CHECK_FALSE(jspdlog::detail::break_down(FIRST_SECOND - 1, false, parts));

    CHECK(jspdlog::detail::break_down(-86400, false, parts)); // before 1970, also on Windows
    CHECK((parts.year == 1969 && parts.month == 12 && parts.day == 31 && parts.utc));

    // Far beyond what any C library converts, in local time too.
    for (const bool local : {false, true})
    {
        CHECK_FALSE(jspdlog::detail::break_down(std::numeric_limits<long long>::max(), local, parts));
        CHECK(parts.utc);
        CHECK_FALSE(jspdlog::detail::break_down(std::numeric_limits<long long>::min(), local, parts));
        CHECK(parts.utc);
    }
}

TEST_CASE("formatter: a timestamp before 1970 is valid in UTC and local time", "[formatter]")
{
    const auto before = spdlog::log_clock::time_point{} - std::chrono::hours(24);
    CHECK(format_at(deterministic_options(), before) == "{\"ts\":\"1969-12-31T00:00:00.000Z\"}\n");

    // Local time, or UTC where the C library cannot convert the second, as on Windows.
    auto opts = no_header_options();
    opts.timestamp.key = "ts";
    opts.timestamp.time_type = spdlog::pattern_time_type::local;
    jspdlog::json_formatter formatter(opts);
    spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
    msg.time = before;
    spdlog::memory_buf_t buf;
    formatter.format(msg, buf);
    const std::string line(buf.data(), buf.size());
    INFO(line);
    const std::regex local(R"re(^\{"ts":"1969-12-3[01]T\d\d:\d\d:\d\d\.000(Z|[+-]\d\d:\d\d)",)re");
    CHECK(std::regex_search(line, local));
#ifdef _WIN32
    CHECK(line.rfind(R"({"ts":"1969-12-31T00:00:00.000Z",)", 0) == 0);
#endif
}

TEST_CASE("formatter: the ends of the clock give a valid line", "[formatter]")
{
    for (const auto time : {spdlog::log_clock::time_point::min(), spdlog::log_clock::time_point::max()})
    {
        for (const auto style : {jspdlog::timestamp_format::rfc3339_nanos, jspdlog::timestamp_format::epoch_millis})
        {
            auto opts = deterministic_options();
            opts.timestamp.format = style;
            std::string line = format_at(opts, time);
            line.pop_back(); // the line terminator
            INFO(line);
            CHECK(test_support::is_single_json_object(line));
        }
    }
}

TEST_CASE("formatter: options that would write a key twice are rejected", "[formatter]")
{
    jspdlog::json_options o;
    const auto rejected = [](const jspdlog::json_options &options) {
        CHECK_THROWS_AS(jspdlog::json_formatter(options), std::invalid_argument);
    };

    SECTION("two header keys")
    {
        o.level_key = "logger";
        rejected(o);
    }
    SECTION("a header key and the message key")
    {
        o.message_key = "timestamp";
        rejected(o);
    }
    SECTION("a header key and the error key")
    {
        o.exception.key = "level";
        rejected(o);
    }
    SECTION("the message key and the error key")
    {
        o.exception.key = "message";
        rejected(o);
    }
    SECTION("the severity key and the source key")
    {
        o.severity_key = "source";
        o.source.enabled = true;
        rejected(o);
    }
    SECTION("a flat call site key and a header key")
    {
        o.source.enabled = true;
        o.source.key = "unused";
        o.source.flat = true;
        o.source.line = "thread";
        rejected(o);
    }
    SECTION("two flat call site keys")
    {
        o.source.enabled = true;
        o.source.key = "unused";
        o.source.flat = true;
        o.source.function = "file";
        rejected(o);
    }
    SECTION("two keys of the call site object")
    {
        o.source.enabled = true;
        o.source.function = "line";
        rejected(o);
    }
    SECTION("the type and message keys of an exception")
    {
        o.exception.type = "message";
        rejected(o);
    }
    SECTION("the type and cause keys of an exception")
    {
        o.exception.type = "cause";
        rejected(o);
    }
    SECTION("the message and cause keys of an exception")
    {
        o.exception.cause = "message";
        rejected(o);
    }
    SECTION("the code key and another member of an exception")
    {
        o.exception.code = "type";
        rejected(o);
        o.exception.code = "cause";
        rejected(o);
    }
    SECTION("the category key and another member of an exception")
    {
        o.exception.category = "message";
        rejected(o);
        o.exception.category = "code";
        rejected(o);
    }
}

TEST_CASE("formatter: keys in different objects, and keys that are off, may be equal", "[formatter]")
{
    jspdlog::json_options o;
    SECTION("the defaults")
    {
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("a header key that is off")
    {
        o.level_key = std::nullopt;
        o.message_key = "level";
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("the call site object and the line")
    {
        o.source.enabled = true;
        o.source.file = "level";
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("source.key is not used in flat mode")
    {
        o.source.enabled = true;
        o.source.key = "level";
        o.source.flat = true;
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("the call site is off")
    {
        o.source.file = "line";
        CHECK_NOTHROW(jspdlog::json_formatter(o));
        o.source.flat = true;
        o.source.line = "level";
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("the exception object and the line")
    {
        o.exception.type = "level";
        o.exception.cause = "logger";
        o.exception.code = "process";
        o.exception.category = "thread";
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
    SECTION("level names and severity numbers")
    {
        o.level_names = {{"x", "x", "x", "x", "x", "x", "x"}};
        o.severity_numbers = {1, 1, 1, 1, 1, 1, 1};
        CHECK_NOTHROW(jspdlog::json_formatter(o));
    }
}

TEST_CASE("formatter: everything that creates a formatter checks the options", "[formatter]")
{
    jspdlog::json_options o;
    o.level_key = "logger";
    std::string what;
    try
    {
        const jspdlog::json_formatter formatter(o);
    }
    catch (const std::invalid_argument &ex)
    {
        what = ex.what();
    }
    CHECK(what == "jspdlog: json_options key \"logger\" is used twice");

    const auto sink = std::make_shared<test_support::capture_sink>();
    CHECK_THROWS_AS(jspdlog::json_logger("t", sink, o), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::json_logger("t", {sink, sink}, o), std::invalid_argument);

    // A rejected call leaves the formatter that was installed.
    const auto logger = test_support::make_plain_logger("t", sink);
    CHECK_THROWS_AS(jspdlog::install_json_formatter(*logger, o), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::install_json_formatter(*sink, o), std::invalid_argument);
    logger->info("x");
    CHECK(sink->last() == R"({"logger":"t","level":"info","message":"x"})");

    jspdlog::error_report_options report;
    report.format = o;
    CHECK_THROWS_AS(jspdlog::error_handler("t", report), std::invalid_argument);
}

#ifdef _MSC_VER // 100 ns ticks reach about 29000 years either side of 1970. Nanosecond clocks end in 2262.
TEST_CASE("formatter: a year outside 0000 to 9999 is null", "[formatter]")
{
    const auto opts = deterministic_options();
    const auto after = spdlog::log_clock::time_point{std::chrono::seconds(253402300800)}; // 10000-01-01
    CHECK(format_at(opts, after) == "{\"ts\":null}\n");
    // The cached second is rebuilt after a null, and a null after a string.
    jspdlog::json_options cached = no_header_options();
    cached.timestamp.key = "ts";
    cached.timestamp.time_type = spdlog::pattern_time_type::utc;
    jspdlog::json_formatter formatter(cached);
    spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
    std::vector<std::string> lines;
    for (const auto time : {after, after, after - std::chrono::seconds(1), after})
    {
        msg.time = time;
        spdlog::memory_buf_t buf;
        formatter.format(msg, buf);
        lines.emplace_back(buf.data(), buf.size());
    }
    const std::string null_line = "{\"ts\":null,\"message\":\"x\"}\n";
    CHECK(lines[0] == null_line);
    CHECK(lines[1] == null_line);
    CHECK(lines[2] == "{\"ts\":\"9999-12-31T23:59:59.000Z\",\"message\":\"x\"}\n");
    CHECK(lines[3] == null_line);
}
#endif
