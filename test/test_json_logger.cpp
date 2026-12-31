#include <jspdlog/factories.h>
#include <jspdlog/jspdlog.h>
#include <jspdlog/macros.h>
#include <jspdlog/presets.h>

#include "test_support.h"

#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/ostream_sink.h>

#include <catch2/catch_test_macros.hpp>

#include <cstdlib>
#include <exception>
#include <mutex>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

using test_support::fixture;

TEST_CASE("json_logger: default header fields", "[json_logger]")
{
    std::ostringstream oss;
    const jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::ostream_sink_mt>(oss));
    logger.info("hello {}", "world");

    // spdlog's %z always renders as +hh:mm.
    const std::regex expected(
        R"(\{"timestamp":"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}[+-]\d{2}:\d{2}","logger":"app","level":"info",)"
        R"("process":\d+,"thread":\d+,"message":"hello world"\}\r?\n)"
    );
    REQUIRE(std::regex_match(oss.str(), expected));
}

TEST_CASE("json_logger: the five call shapes", "[json_logger]")
{
    const fixture f;

    f.logger.info("plain");
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"plain"})");

    f.logger.warn("{} + {}", 1, 2);
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"1 + 2"})");

    f.logger.debug(std::string{"runtime"});
    CHECK(f.last() == R"({"logger":"t","level":"debug","message":"runtime"})");

    f.logger.trace({"k", 1});
    CHECK(f.last() == R"({"logger":"t","level":"trace","k":1})");

    f.logger.error({"a", "x", "b", true}, "{} done", "job");
    CHECK(f.last() == R"({"logger":"t","level":"error","a":"x","b":true,"message":"job done"})");

    f.logger.critical({"k", 2}, std::string{"value form"});
    CHECK(f.last() == R"({"logger":"t","level":"critical","k":2,"message":"value form"})");
}

TEST_CASE("json_logger: runtime strings are messages, typed values are not", "[json_logger]")
{
    const fixture f;
    const char *c_string = "runtime";
    f.logger.info(c_string);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"runtime"})");
    f.logger.info(std::string_view{"view {}"});
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"view {}"})");
    f.logger.info(static_cast<const char *>(nullptr));
    CHECK(f.last() == R"({"logger":"t","level":"info","message":""})");
    f.logger.info({"k", 1}, std::string{"braces {} stay"});
    CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"message":"braces {} stay"})");
#if !JSPDLOG_DETAIL_STD_FORMAT // std::format has no runtime format strings before C++26
    f.logger.info(spdlog::fmt_lib::runtime("{} and {}"), 1, 2);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"1 and 2"})");
#endif
}

TEST_CASE("json_logger: a literal without arguments is the message as it is", "[json_logger]")
{
    const fixture f;
    std::vector<std::string> errors;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string &what) { errors.push_back(what); });
    f.logger.info("{} and {{}}");
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"{} and {{}}"})");
    f.logger.info({"k", 1}, "x {}");
    CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"message":"x {}"})");
    f.logger.error(std::runtime_error("boom"), "100% {");
    CHECK(f.last().find(R"("message":"100% {"})") != std::string::npos);
    // A const array that is not a literal is the same.
    const char constant[] = "{{";
    f.logger.info(constant);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"{{"})");
    CHECK(errors.empty());
}

// Whether a call compiles. The logger is a template parameter, so a call of a deleted overload is only a false.
#define JSPDLOG_TEST_ACCEPTS(name, ...)                                                                                \
    template <typename Logger, typename = void>                                                                        \
    inline constexpr bool name = false;                                                                                \
    template <typename Logger>                                                                                         \
    inline constexpr bool name<Logger, std::void_t<decltype(std::declval<const Logger &>().__VA_ARGS__)>> = true

namespace
{
JSPDLOG_TEST_ACCEPTS(accepts_pair_v, info({"k", "v"}));
JSPDLOG_TEST_ACCEPTS(accepts_exception_pair_v, error(std::declval<const std::runtime_error &>(), {"k", "v"}));
JSPDLOG_TEST_ACCEPTS(accepts_log_pair_v, log(jspdlog::level::info, {"k", "v"}));
JSPDLOG_TEST_ACCEPTS(accepts_single_v, info({"k"}));
JSPDLOG_TEST_ACCEPTS(accepts_single_std_string_v, info({std::declval<const std::string &>()}));
JSPDLOG_TEST_ACCEPTS(accepts_single_message_v, info({"k"}, "m"));
JSPDLOG_TEST_ACCEPTS(accepts_single_format_v, info({"k"}, "m {}", 1));
JSPDLOG_TEST_ACCEPTS(accepts_exception_single_v, error(std::declval<const std::runtime_error &>(), {"k"}));
JSPDLOG_TEST_ACCEPTS(accepts_exception_single_message_v, error(std::declval<const std::runtime_error &>(), {"k"}, "m"));
JSPDLOG_TEST_ACCEPTS(accepts_log_single_v, log(jspdlog::level::info, {"k"}));
JSPDLOG_TEST_ACCEPTS(accepts_log_single_message_v, log(jspdlog::level::info, {"k"}, "m"));
JSPDLOG_TEST_ACCEPTS(
    accepts_log_exception_single_v, log(jspdlog::level::err, std::declval<const std::runtime_error &>(), {"k"}, "m")
);
// The inner braces must not make a message of the string either, as an initializer of fmt::runtime's type would.
JSPDLOG_TEST_ACCEPTS(accepts_nested_pair_v, info({{"k", "v"}}, "m"));
JSPDLOG_TEST_ACCEPTS(accepts_nested_v, info({{"k"}}));
JSPDLOG_TEST_ACCEPTS(accepts_nested_message_v, info({{"k"}}, "m"));
JSPDLOG_TEST_ACCEPTS(accepts_nested_format_v, info({{"k"}}, "m {}", 1));
JSPDLOG_TEST_ACCEPTS(accepts_nested_exception_v, error(std::declval<const std::runtime_error &>(), {{"k"}}));
JSPDLOG_TEST_ACCEPTS(
    accepts_nested_exception_message_v, error(std::declval<const std::runtime_error &>(), {{"k"}}, "m")
);
JSPDLOG_TEST_ACCEPTS(accepts_nested_log_v, log(jspdlog::level::info, {{"k"}}, "m"));

template <typename Logger>
constexpr bool rejects_every_nested_single_string()
{
    return !accepts_nested_v<Logger> && !accepts_nested_message_v<Logger> && !accepts_nested_format_v<Logger> &&
           !accepts_nested_exception_v<Logger> && !accepts_nested_exception_message_v<Logger> &&
           !accepts_nested_log_v<Logger>;
}

template <typename Logger>
constexpr bool rejects_every_single_string()
{
    return !accepts_single_v<Logger> && !accepts_single_std_string_v<Logger> && !accepts_single_message_v<Logger> &&
           !accepts_single_format_v<Logger> && !accepts_exception_single_v<Logger> &&
           !accepts_exception_single_message_v<Logger> && !accepts_log_single_v<Logger> &&
           !accepts_log_single_message_v<Logger> && !accepts_log_exception_single_v<Logger>;
}
} // namespace

TEST_CASE("json_logger: a braced list with a single string is rejected in every call form", "[json_logger]")
{
    // The same check accepts the forms with a value, so it does not fail for another reason.
    STATIC_CHECK(accepts_pair_v<jspdlog::json_logger>);
    STATIC_CHECK(accepts_exception_pair_v<jspdlog::json_logger>);
    STATIC_CHECK(accepts_log_pair_v<jspdlog::json_logger>);
    STATIC_CHECK(rejects_every_single_string<jspdlog::json_logger>());
    STATIC_CHECK(rejects_every_single_string<jspdlog::located_logger>());
    STATIC_CHECK(accepts_nested_pair_v<jspdlog::json_logger>);
    STATIC_CHECK(rejects_every_nested_single_string<jspdlog::json_logger>());
    STATIC_CHECK(rejects_every_nested_single_string<jspdlog::located_logger>());
}

TEST_CASE("json_logger: the calls next to a rejected single string still work", "[json_logger]")
{
    const fixture f;
    const std::string head = R"({"logger":"t","level":"info")";
    f.logger.info("");
    CHECK(f.last() == head + R"(,"message":""})");
    f.logger.info({});
    CHECK(f.last() == head + "}");
    f.logger.info({}, "m");
    CHECK(f.last() == head + R"(,"message":"m"})");
    f.logger.info({"k", "v"});
    CHECK(f.last() == head + R"(,"k":"v"})");
    const std::string text = "k";
    f.logger.info({text, text}, "m {}", 1);
    CHECK(f.last() == head + R"(,"k":"k","message":"m 1"})");
    const jspdlog::fields object{"k", 1};
    f.logger.info({object}, "m");
    CHECK(f.last() == head + R"(,"k":1,"message":"m"})");
}

TEST_CASE("json_logger: a writable char buffer is a runtime string", "[json_logger]")
{
    const fixture f;
    // Must stay writable: a const char array would be a format string.
    // NOLINTNEXTLINE(misc-const-correctness)
    char buffer[32] = "filled {} at run time";
    f.logger.info(buffer);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"filled {} at run time"})");
    f.logger.info({"k", 1}, buffer);
    CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"message":"filled {} at run time"})");

    // NOLINTNEXTLINE(misc-const-correctness)
    char unterminated[3] = {'a', 'b', 'c'};
    f.logger.warn(unterminated);
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"abc"})");
}

TEST_CASE("json_logger: log(level, ...) takes the level at runtime", "[json_logger]")
{
    const fixture f;
    const std::vector<jspdlog::level> levels{jspdlog::level::info, jspdlog::level::err};
    for (const auto lvl : levels)
    {
        f.logger.log(lvl, {"n", 1}, "x");
    }
    REQUIRE(f.sink->lines.size() == 2);
    CHECK(f.sink->lines[0] == R"({"logger":"t","level":"info","n":1,"message":"x"})");
    CHECK(f.sink->lines[1] == R"({"logger":"t","level":"error","n":1,"message":"x"})");
}

TEST_CASE("json_logger: logging through a const reference", "[json_logger]")
{
    const fixture f;
    const jspdlog::json_logger &logger = f.logger;
    logger.info({"k", 1}, "const {}", "ref");
    CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"message":"const ref"})");
    logger.log(jspdlog::level::warn, std::string{"value"});
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"value"})");
}

namespace
{

// Counts the flushes that reach the sink.
class flush_counting_sink final : public spdlog::sinks::base_sink<std::mutex>
{
public:
    int flushes = 0;

protected:
    void sink_it_(const spdlog::details::log_msg & /*msg*/) override {}
    void flush_() override { ++flushes; }
};

} // namespace

TEST_CASE("json_logger: flushing through a const reference", "[json_logger]")
{
    const auto sink = std::make_shared<flush_counting_sink>();
    const jspdlog::json_logger logger("t", sink);
    logger.flush();
    CHECK(sink->flushes == 1);

    const jspdlog::json_logger null;
    null.flush();
}

static_assert(std::is_nothrow_default_constructible_v<jspdlog::json_logger>);
static_assert(std::is_nothrow_move_constructible_v<jspdlog::json_logger>);
static_assert(!std::is_convertible_v<jspdlog::json_logger, bool>, "the conversion to bool is explicit");

namespace
{

// Every member of a null logger does nothing, and says that there is nothing.
void check_null_logger(jspdlog::json_logger &logger)
{
    CHECK_FALSE(logger);
    CHECK_FALSE(logger.should_log(jspdlog::level::critical));
    CHECK_FALSE(logger.should_log(jspdlog::level::off));
    CHECK(logger.log_level() == jspdlog::level::off);
    logger.set_level(jspdlog::level::trace);
    CHECK(logger.log_level() == jspdlog::level::off);
    logger.flush();
    logger.flush_on(jspdlog::level::info);
    CHECK(logger.name().empty());
    CHECK(logger.context().empty());
    CHECK(logger.spdlog_logger() == nullptr);
    const auto child = logger.with({"a", 1});
    CHECK_FALSE(child);
    CHECK(child.context().empty());

    int runs = 0;
    const auto count = [&runs] { return ++runs; };
    logger.critical("x");
    logger.critical("{}", test_support::throws_when_formatted{});
    logger.critical({"n", count});
    logger.critical({"n", count}, "x");
    logger.critical(std::runtime_error("boom"));
    logger.critical(std::exception_ptr{}, {"n", count}, "x");
    logger.log(jspdlog::level::critical, {"n", count}, "x");
    logger.at({}).critical({"n", count}, "x");
    child.at({}).log(jspdlog::level::critical, "x");
    JSPDLOG_CRITICAL(logger, {"n", count}, "{}", count());
    JSPDLOG_LOG(logger, jspdlog::level::critical, "{}", count());
    CHECK(runs == 0);
}

} // namespace

TEST_CASE("json_logger: a default-constructed logger is a null logger", "[json_logger]")
{
    jspdlog::json_logger logger;
    check_null_logger(logger);
}

TEST_CASE("json_logger: a moved-from logger is a null logger", "[json_logger]")
{
    const fixture f;
    auto source = f.logger.with({"a", 1});
    CHECK(source);

    SECTION("after a move construction")
    {
        const jspdlog::json_logger target = std::move(source);
        // NOLINTNEXTLINE(bugprone-use-after-move,hicpp-invalid-access-moved): the moved-from state is the point
        check_null_logger(source);
        CHECK(target);
        target.info("moved");
    }
    SECTION("after a move assignment")
    {
        jspdlog::json_logger target;
        target = std::move(source);
        // NOLINTNEXTLINE(bugprone-use-after-move,hicpp-invalid-access-moved): the moved-from state is the point
        check_null_logger(source);
        CHECK(target);
        target.info("moved");
    }
    CHECK(f.sink->lines.size() == 1);
    CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"message":"moved"})");
}

TEST_CASE("json_logger: a member that is set later", "[json_logger]")
{
    struct service
    {
        jspdlog::json_logger log;
    };
    const fixture f;
    service s;
    s.log.info("dropped");
    CHECK(f.sink->lines.empty());
    s.log = f.logger.with({"service", "db"});
    REQUIRE(s.log);
    s.log.info("written");
    CHECK(f.last() == R"({"logger":"t","level":"info","service":"db","message":"written"})");
    s.log = {};
    CHECK_FALSE(s.log);
    s.log.info("dropped");
    CHECK(f.sink->lines.size() == 1);
}

TEST_CASE("version macros match the CMake project version", "[version]")
{
    const std::string from_macros = std::to_string(JSPDLOG_VERSION_MAJOR) + "." +
                                    std::to_string(JSPDLOG_VERSION_MINOR) + "." + std::to_string(JSPDLOG_VERSION_PATCH);
    CHECK(from_macros == JSPDLOG_TEST_PROJECT_VERSION);
    CHECK(JSPDLOG_VERSION == (JSPDLOG_VERSION_MAJOR * 10000) + (JSPDLOG_VERSION_MINOR * 100) + JSPDLOG_VERSION_PATCH);
}

TEST_CASE("json_logger: level filtering", "[json_logger]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::warn);
    CHECK(f.logger.log_level() == jspdlog::level::warn);
    CHECK_FALSE(f.logger.should_log(jspdlog::level::info));
    CHECK(f.logger.should_log(jspdlog::level::err));

    f.logger.info("dropped");
    f.logger.info({"k", 1});
    f.logger.error("kept");
    REQUIRE(f.sink->lines.size() == 1);
    CHECK(f.last() == R"({"logger":"t","level":"error","message":"kept"})");
}

TEST_CASE("json_logger: messages are escaped", "[json_logger]")
{
    const fixture f;
    // Expected values with backslashes live outside CHECK(): MSVC mis-stringifies
    // such raw literals inside Catch2's expression capture.
    f.logger.info("quote \" backslash \\ newline \n tab \t ctl \x01");
    const std::string escaped =
        R"({"logger":"t","level":"info","message":"quote \" backslash \\ newline \n tab \t ctl \u0001"})";
    CHECK(f.last() == escaped);

    f.logger.info("{}", "braces {} stay");
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"braces {} stay"})");
}

TEST_CASE("json_logger: logger names cannot break the pattern", "[json_logger]")
{
    SECTION("JSON specials")
    {
        const fixture f("we\"ird\\name");
        f.logger.info("hi");
        const std::string expected = R"({"logger":"we\"ird\\name","level":"info","message":"hi"})";
        CHECK(f.last() == expected);
    }
    SECTION("spdlog pattern flags")
    {
        const fixture f("50%off-%v-%n");
        f.logger.info("hi");
        CHECK(f.last() == R"({"logger":"50%off-%v-%n","level":"info","message":"hi"})");
    }
}

TEST_CASE("json_logger: with", "[json_logger]")
{
    const fixture f;
    auto child = f.logger.with({"request_id", "abc", "user", 1});

    SECTION("child carries the bound fields, parent does not")
    {
        child.info("in child");
        CHECK(f.last() == R"({"logger":"t","level":"info","request_id":"abc","user":1,"message":"in child"})");
        f.logger.info("in parent");
        CHECK(f.last() == R"({"logger":"t","level":"info","message":"in parent"})");
        CHECK(child.context().size() == 2);
        CHECK(f.logger.context().empty());
    }
    SECTION("fields-only call on a child")
    {
        child.info(jspdlog::fields{});
        CHECK(f.last() == R"({"logger":"t","level":"info","request_id":"abc","user":1})");
    }
    SECTION("per-call fields follow the bound ones")
    {
        child.info({"extra", 1, "a", true}, "x");
        const std::string expected =
            R"({"logger":"t","level":"info","request_id":"abc","user":1,"extra":1,"a":true,"message":"x"})";
        CHECK(f.last() == expected);
    }
    SECTION("nested with: newer values win")
    {
        const auto grandchild = child.with({"user", 3});
        grandchild.info("x");
        CHECK(f.last() == R"({"logger":"t","level":"info","request_id":"abc","user":3,"message":"x"})");
    }
    SECTION("a replaced key keeps its position in the child")
    {
        const auto grandchild = child.with({"new", true, "request_id", "r2"});
        grandchild.info("x");
        CHECK(f.last() == R"({"logger":"t","level":"info","request_id":"r2","user":1,"new":true,"message":"x"})");
        CHECK(grandchild.context().size() == 3);
    }
    SECTION("children share the spdlog logger")
    {
        CHECK(child.spdlog_logger() == f.logger.spdlog_logger());
        child.set_level(jspdlog::level::off);
        CHECK(f.logger.log_level() == jspdlog::level::off);
    }
}

TEST_CASE("json_options: header fields can be renamed and omitted", "[json_options]")
{
    SECTION("rename")
    {
        auto opts = test_support::deterministic_options();
        opts.logger_key = "svc";
        opts.level_key = "severity";
        const fixture f("t", opts);
        f.logger.info("hi");
        CHECK(f.last() == R"({"svc":"t","severity":"info","message":"hi"})");
    }
    SECTION("keys are neither spdlog patterns nor format strings")
    {
        auto opts = test_support::deterministic_options();
        opts.logger_key = "{}";
        opts.level_key = "%v";
        const fixture f("t", opts);
        f.logger.info("hi");
        CHECK(f.last() == R"({"{}":"t","%v":"info","message":"hi"})");
    }
    SECTION("all fields omitted")
    {
        auto opts = test_support::deterministic_options();
        opts.logger_key = std::nullopt;
        opts.level_key = std::nullopt;
        const fixture f("t", opts);

        f.logger.info("hi");
        CHECK(f.last() == R"({"message":"hi"})");
        f.logger.info({"k", 1});
        CHECK(f.last() == R"({"k":1})");
        f.logger.info(jspdlog::fields{});
        CHECK(f.last() == "{}");
        f.logger.with({"b", 2}).info("x");
        CHECK(f.last() == R"({"b":2,"message":"x"})");
    }
}

TEST_CASE("json_options: eol and time type", "[json_options]")
{
    std::ostringstream oss;
    jspdlog::json_options opts; // the default eol, a line feed on every platform
    opts.timestamp.time_type = spdlog::pattern_time_type::utc;
    const jspdlog::json_logger logger("t", std::make_shared<spdlog::sinks::ostream_sink_mt>(oss), opts);
    logger.info("x");

    const std::string out = oss.str();
    REQUIRE(out.size() > 2);
    CHECK(out.back() == '\n');
    CHECK(out[out.size() - 2] == '}');
    const std::regex utc_timestamp(R"("timestamp":"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}\.\d{3}Z")");
    CHECK(std::regex_search(out, utc_timestamp));

    SECTION("empty eol suppresses the terminator")
    {
        std::ostringstream oss2;
        jspdlog::json_options no_eol;
        no_eol.eol = "";
        const jspdlog::json_logger l2("t", std::make_shared<spdlog::sinks::ostream_sink_mt>(oss2), no_eol);
        l2.info("x");
        CHECK(oss2.str().back() == '}');
    }
}

TEST_CASE("json_logger: construction", "[json_logger]")
{
    SECTION("multiple sinks via init list and iterator range")
    {
        const auto s1 = std::make_shared<test_support::capture_sink>();
        const auto s2 = std::make_shared<test_support::capture_sink>();
        const jspdlog::json_logger a("a", {s1, s2}, test_support::deterministic_options());
        a.info("x");
        CHECK(s1->last() == s2->last());

        std::vector<spdlog::sink_ptr> sinks{s1, s2};
        const jspdlog::json_logger b("b", sinks.begin(), sinks.end(), test_support::deterministic_options());
        b.info("y");
        CHECK(s1->last() == R"({"logger":"b","level":"info","message":"y"})");
        CHECK(s2->last() == s1->last());
    }
    SECTION("null sinks are rejected")
    {
        CHECK_THROWS_AS(jspdlog::json_logger("x", spdlog::sink_ptr{}), std::invalid_argument);
        CHECK_THROWS_AS(
            jspdlog::json_logger("x", {std::make_shared<test_support::capture_sink>(), spdlog::sink_ptr{}}),
            std::invalid_argument
        );
    }
    SECTION("install_json_formatter and wrap take over an existing logger")
    {
        const auto sink = std::make_shared<test_support::capture_sink>();
        auto raw = std::make_shared<spdlog::logger>("raw", sink);
        raw->set_pattern("%v");
        jspdlog::install_json_formatter(*raw, test_support::deterministic_options());
        const auto logger = jspdlog::json_logger::wrap(raw, jspdlog::keep_formatters);
        logger.info("adopted");
        CHECK(sink->last() == R"({"logger":"raw","level":"info","message":"adopted"})");
        CHECK(logger.spdlog_logger() == raw);
    }
    SECTION("wrap with options installs a formatter on every sink")
    {
        const auto s1 = std::make_shared<test_support::capture_sink>();
        const auto s2 = std::make_shared<test_support::capture_sink>();
        const auto raw = std::make_shared<spdlog::logger>("raw", spdlog::sinks_init_list{s1, s2});
        raw->set_pattern("%v");
        const auto logger = jspdlog::json_logger::wrap(raw, test_support::deterministic_options());
        logger.info({"k", 1}, "x");
        CHECK(s1->last() == R"({"logger":"raw","level":"info","k":1,"message":"x"})");
        CHECK(s2->last() == s1->last());
        CHECK(logger.spdlog_logger() == raw);

        // An empty braced list means the default options, which write a timestamp.
        jspdlog::json_logger::wrap(raw, {}).info({"k", 1}, "x");
        CHECK(s1->last().find(R"({"timestamp":")") == 0);
        CHECK(s1->last().find(R"("k":1,"message":"x"})") != std::string::npos);
    }
    SECTION("wrap rejects null and invalid options, and then leaves the formatters alone")
    {
        CHECK_THROWS_AS(jspdlog::json_logger::wrap(nullptr, jspdlog::keep_formatters), std::invalid_argument);
        CHECK_THROWS_AS(jspdlog::json_logger::wrap(nullptr, {}), std::invalid_argument);
        const fixture f;
        auto invalid = test_support::deterministic_options();
        invalid.level_key = invalid.logger_key;
        CHECK_THROWS_AS(jspdlog::json_logger::wrap(f.logger.spdlog_logger(), invalid), std::invalid_argument);
        f.logger.info({"k", 1}, "x");
        CHECK(f.last() == R"({"logger":"t","level":"info","k":1,"message":"x"})");
    }
}

TEST_CASE("json_logger: wrap with keep_formatters keeps the formatters of the sinks", "[json_logger]")
{
    auto ecs = jspdlog::presets::ecs();
    ecs.timestamp.key = std::nullopt;
    ecs.process_key = std::nullopt;
    ecs.thread_key = std::nullopt;
    auto datadog = jspdlog::presets::datadog();
    datadog.timestamp.key = std::nullopt;
    datadog.thread_key = std::nullopt;
    const auto first = std::make_shared<test_support::capture_sink>();
    const auto second = std::make_shared<test_support::capture_sink>();
    jspdlog::install_json_formatter(*first, ecs);
    jspdlog::install_json_formatter(*second, datadog);

    const auto raw = std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{first, second});
    const auto db = jspdlog::json_logger::wrap(raw, jspdlog::keep_formatters);
    CHECK(db.spdlog_logger() == raw);
    CHECK(db.context().empty());
    // Each sink writes its own schema, exceptions included.
    db.error(std::runtime_error("boom"), {"k", 1}, "x");
    CHECK(
        first->last() == R"({"log.logger":"db","log.level":"error",)"
                         R"("k":1,"error":{"type":"std::runtime_error","message":"boom"},"message":"x"})"
    );
    CHECK(
        second->last() == R"({"logger.name":"db","status":"error",)"
                          R"("k":1,"error":{"kind":"std::runtime_error","message":"boom"},"message":"x"})"
    );

    // A second logger on the same sinks changes nothing about them.
    const auto http = jspdlog::json_logger::wrap(
        std::make_shared<spdlog::logger>("http", spdlog::sinks_init_list{first, second}), jspdlog::keep_formatters
    );
    http.with({"a", 1}).info("y");
    CHECK(first->last() == R"({"log.logger":"http","log.level":"info","a":1,"message":"y"})");
    CHECK(second->last() == R"({"logger.name":"http","status":"info","a":1,"message":"y"})");
}

TEST_CASE("json_logger: wrap on a sink without a json_formatter shows the payload protocol", "[json_logger]")
{
    const auto sink = std::make_shared<test_support::capture_sink>();
    sink->set_pattern("%v");
    const auto logger =
        jspdlog::json_logger::wrap(std::make_shared<spdlog::logger>("t", sink), jspdlog::keep_formatters);
    logger.info({"k", 1}, "x");
    const auto &token = jspdlog::detail::process_token();
    // The version byte, then the sizes of the fields and of the exception section.
    CHECK(sink->last() == std::string(token.data(), token.size()) + R"(30000000600000000,"k":1"x")");
}

TEST_CASE("json_logger: one set of options writes the whole line of a shared sink", "[json_logger]")
{
    auto ecs = jspdlog::presets::ecs();
    ecs.timestamp.key = std::nullopt;
    ecs.process_key = std::nullopt;
    ecs.thread_key = std::nullopt;
    auto datadog = jspdlog::presets::datadog();
    datadog.timestamp.key = std::nullopt;
    datadog.thread_key = std::nullopt;
    const auto sink = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_logger first("a", sink, ecs);
    const jspdlog::json_logger last("b", sink, datadog);

    // The options of the logger created last apply to both, to the header and to the exception of the call. An
    // exception that is a field value has the fixed keys.
    const std::runtime_error ex("boom");
    const std::string tail = R"("status":"error","e":{"type":"std::runtime_error","message":"boom"},)"
                             R"("error":{"kind":"std::runtime_error","message":"boom"},"message":"x"})";
    first.error(ex, {"e", ex}, "x");
    CHECK(sink->last() == R"({"logger.name":"a",)" + tail);
    last.error(ex, {"e", ex}, "x");
    CHECK(sink->last() == R"({"logger.name":"b",)" + tail);
}

TEST_CASE("json_logger: copies are small and share their context", "[json_logger]")
{
    STATIC_CHECK(sizeof(jspdlog::json_logger) <= 4 * sizeof(void *));
    const fixture f;
    const auto child = f.logger.with({"a", 1});
    auto copy = child;
    copy.set_level(copy.log_level());
    CHECK(&copy.context() == &child.context());
    CHECK(&f.logger.context() != &child.context());
    // A child with nothing new shares the context too.
    const auto same = child.with(jspdlog::fields{});
    CHECK(&same.context() == &child.context());
}

TEST_CASE("json_logger: clone has another name, the same sinks and the same bound fields", "[json_logger]")
{
    const fixture f("app");
    const auto bound = f.logger.with({"service", "checkout"});
    const jspdlog::json_logger storage = bound.clone("storage");
    CHECK(storage.name() == "storage");
    CHECK(bound.name() == "app");
    CHECK(&storage.context() == &bound.context());
    CHECK(storage.spdlog_logger() != bound.spdlog_logger());
    CHECK(storage.spdlog_logger()->sinks() == bound.spdlog_logger()->sinks());

    storage.info({"rows", 3}, "done");
    CHECK(f.last() == R"({"logger":"storage","level":"info","service":"checkout","rows":3,"message":"done"})");
    // A child of the clone writes through it too.
    storage.with({"table", "t"}).info("child");
    CHECK(f.last() == R"({"logger":"storage","level":"info","service":"checkout","table":"t","message":"child"})");
}

TEST_CASE("json_logger: a clone starts with the same level and has its own from then on", "[json_logger]")
{
    fixture f("app");
    f.logger.set_level(jspdlog::level::err);
    f.logger.flush_on(jspdlog::level::critical);
    std::vector<std::string> errors;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string &what) { errors.push_back(what); });

    jspdlog::json_logger storage = f.logger.clone("storage");
    CHECK(storage.log_level() == jspdlog::level::err);
    CHECK(storage.spdlog_logger()->flush_level() == jspdlog::level::critical);
    storage.error("x {}", test_support::bad_alloc_when_formatted{});
    CHECK(errors.size() == 1);

    storage.set_level(jspdlog::level::warn);
    CHECK(f.logger.log_level() == jspdlog::level::err);
    storage.warn("from the clone");
    f.logger.warn("dropped");
    REQUIRE(f.sink->lines.size() == 1);
    CHECK(f.last() == R"({"logger":"storage","level":"warning","message":"from the clone"})");
    f.logger.set_level(jspdlog::level::trace);
    CHECK(storage.log_level() == jspdlog::level::warn);
}

TEST_CASE("json_logger: the clone of a null logger is a null logger", "[json_logger]")
{
    const jspdlog::json_logger none;
    const jspdlog::json_logger copy = none.clone("x");
    CHECK_FALSE(copy);
    CHECK(copy.name().empty());
    CHECK(copy.spdlog_logger() == nullptr);
}

TEST_CASE("json_logger: a clone of an asynchronous logger writes, also once its source is gone", "[json_logger]")
{
    const auto sink = std::make_shared<test_support::capture_sink>();
    {
        jspdlog::json_logger clone;
        {
            const auto source = jspdlog::make_async_logger("app", {sink}, test_support::deterministic_options());
            clone = source.with({"a", 1}).clone("worker");
            source.info("from the source");
        }
        clone.info({"n", 2}, "from the clone");
        // A clone of a clone keeps the worker too.
        const jspdlog::json_logger second = clone.clone("second");
        clone = {};
        second.info("from the second");
        // The last copy writes what is queued.
    }
    const std::vector<std::string> expected = {
        R"({"logger":"app","level":"info","message":"from the source"})",
        R"({"logger":"worker","level":"info","a":1,"n":2,"message":"from the clone"})",
        R"({"logger":"second","level":"info","a":1,"message":"from the second"})",
    };
    CHECK(sink->lines == expected);
}

namespace
{

// Whether every call form of a logger type, at every level, is declared noexcept.
template <typename Logger>
constexpr bool calls_are_noexcept()
{
    const auto check = []([[maybe_unused]] const Logger &l,
                          [[maybe_unused]] const jspdlog::fields &f,
                          [[maybe_unused]] const std::runtime_error &ex,
                          [[maybe_unused]] const std::exception_ptr &p,
                          [[maybe_unused]] int n) {
#define JSPDLOG_TEST_FORMS(call, ...)                                                                                  \
    static_assert(noexcept(l.call(__VA_ARGS__ "m")));                                                                  \
    static_assert(noexcept(l.call(__VA_ARGS__ "{}", n)));                                                              \
    static_assert(noexcept(l.call(__VA_ARGS__{"k", n})));                                                              \
    static_assert(noexcept(l.call(__VA_ARGS__{"k", n}, "m")));                                                         \
    static_assert(noexcept(l.call(__VA_ARGS__{"k", n}, "{}", n)));                                                     \
    static_assert(noexcept(l.call(__VA_ARGS__ f)));                                                                    \
    static_assert(noexcept(l.call(__VA_ARGS__ f, "{}", n)));                                                           \
    static_assert(noexcept(l.call(__VA_ARGS__ ex)));                                                                   \
    static_assert(noexcept(l.call(__VA_ARGS__ ex, {"k", n})));                                                         \
    static_assert(noexcept(l.call(__VA_ARGS__ ex, f)));                                                                \
    static_assert(noexcept(l.call(__VA_ARGS__ ex, "{}", n)));                                                          \
    static_assert(noexcept(l.call(__VA_ARGS__ ex, {"k", n}, "{}", n)));                                                \
    static_assert(noexcept(l.call(__VA_ARGS__ ex, f, "m")));                                                           \
    static_assert(noexcept(l.call(__VA_ARGS__ p)));                                                                    \
    static_assert(noexcept(l.call(__VA_ARGS__ p, {"k", n})));                                                          \
    static_assert(noexcept(l.call(__VA_ARGS__ p, "m")));                                                               \
    static_assert(noexcept(l.call(__VA_ARGS__ p, f, "{}", n)))
        JSPDLOG_TEST_FORMS(trace, );
        JSPDLOG_TEST_FORMS(debug, );
        JSPDLOG_TEST_FORMS(info, );
        JSPDLOG_TEST_FORMS(warn, );
        JSPDLOG_TEST_FORMS(error, );
        JSPDLOG_TEST_FORMS(critical, );
        JSPDLOG_TEST_FORMS(log, jspdlog::level::info, );
#undef JSPDLOG_TEST_FORMS
    };
    static_cast<void>(check);
    return true;
}

} // namespace

static_assert(jspdlog::level_from_name("Warning") == jspdlog::level::warn, "level_from_name is constexpr");

TEST_CASE("json_logger: level_from_name reads every level name in any case", "[json_logger]")
{
    using jspdlog::level;
    CHECK(jspdlog::level_from_name("trace") == level::trace);
    CHECK(jspdlog::level_from_name("DEBUG") == level::debug);
    CHECK(jspdlog::level_from_name("Info") == level::info);
    CHECK(jspdlog::level_from_name("warn") == level::warn);
    CHECK(jspdlog::level_from_name("WARNING") == level::warn);
    CHECK(jspdlog::level_from_name("err") == level::err);
    CHECK(jspdlog::level_from_name("error") == level::err);
    CHECK(jspdlog::level_from_name("critical") == level::critical);
    CHECK(jspdlog::level_from_name("off") == level::off);
    // Anything else is empty, where spdlog's from_str would return off.
    CHECK_FALSE(jspdlog::level_from_name("").has_value());
    CHECK_FALSE(jspdlog::level_from_name("inf").has_value());
    CHECK_FALSE(jspdlog::level_from_name(" info").has_value());
    CHECK_FALSE(jspdlog::level_from_name("fatal").has_value());
    CHECK_FALSE(jspdlog::level_from_name(std::string_view("info\0", 5)).has_value());
}

namespace
{
// Sets an environment variable, or removes it for a null value. On Windows an empty value removes it too.
void set_env(const char *name, const char *value)
{
#ifdef _WIN32
    _putenv_s(name, value == nullptr ? "" : value);
#else
    if (value == nullptr)
    {
        unsetenv(name); // NOLINT(concurrency-mt-unsafe): the test runs on one thread
    }
    else
    {
        setenv(name, value, 1); // NOLINT(concurrency-mt-unsafe): the test runs on one thread
    }
#endif
}
} // namespace

TEST_CASE("json_logger: level_from_env reads a level from an environment variable", "[json_logger]")
{
    using jspdlog::level;
    const char *const name = "JSPDLOG_TEST_LEVEL_FROM_ENV";

    set_env(name, nullptr);
    CHECK_FALSE(jspdlog::level_from_env(name).has_value());
#ifndef _WIN32
    set_env(name, "");
    CHECK_FALSE(jspdlog::level_from_env(name).has_value());
#endif
    const std::pair<const char *, level> names[] = {
        {"trace", level::trace},
        {"debug", level::debug},
        {"INFO", level::info},
        {"warn", level::warn},
        {"warning", level::warn},
        {"err", level::err},
        {"error", level::err},
        {"critical", level::critical},
        {"Off", level::off},
    };
    for (const auto &[text, expected] : names)
    {
        set_env(name, text);
        CHECK(jspdlog::level_from_env(name) == expected);
    }
    set_env(name, "loud");
    CHECK_FALSE(jspdlog::level_from_env(name).has_value());
    set_env(name, nullptr);
    CHECK_FALSE(jspdlog::level_from_env(nullptr).has_value());
}

TEST_CASE("json_logger: the logging calls are noexcept", "[json_logger]")
{
    STATIC_CHECK(calls_are_noexcept<jspdlog::json_logger>());
    STATIC_CHECK(calls_are_noexcept<jspdlog::located_logger>());

    // set_level and flush_on are not const, but nothing here is evaluated.
    jspdlog::json_logger none; // NOLINT(misc-const-correctness)
    STATIC_CHECK(noexcept(none.flush()));
    STATIC_CHECK(noexcept(none.flush_on(jspdlog::level::info)));
    STATIC_CHECK(noexcept(none.set_level(jspdlog::level::info)));
}
