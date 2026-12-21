// The optional JSPDLOG_* macros evaluate none of their arguments when the level is off. This file uses the default
// JSPDLOG_ACTIVE_LEVEL; test_active_level.cpp builds with another one and links into the same executable.

#include <jspdlog/jspdlog.h>
#include <jspdlog/macros.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <functional>
#include <string>
#include <system_error>
#include <utility>

using test_support::fixture;

// Defined here, with the default active level, and called from test_active_level.cpp.
// NOLINTNEXTLINE(misc-use-internal-linkage): called from test_active_level.cpp
bool default_unit_debug_macro_writes();
bool default_unit_debug_macro_writes()
{
    fixture f;
    f.logger.set_level(jspdlog::level::trace);
    JSPDLOG_DEBUG(f.logger, {"unit", "default"}, "debug in a unit with the default active level");
    return f.sink->lines.size() == 1;
}

namespace
{

// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): counted by next()
int evaluations = 0;
int next()
{
    return ++evaluations;
}

} // namespace

TEST_CASE("macros: nothing in the call is evaluated when the level is off", "[macros]")
{
    fixture f;
    evaluations = 0;

    f.logger.set_level(jspdlog::level::off);
    JSPDLOG_INFO(f.logger, {"v", next()}, "format argument {}", next());
    JSPDLOG_INFO(f.logger, {"v", next()});
    JSPDLOG_INFO(f.logger, "format argument {}", next());
    JSPDLOG_LOG(f.logger, jspdlog::level::err, {"v", next()}, "x {}", next());
    CHECK(evaluations == 0);
    CHECK(f.sink->lines.empty());

    f.logger.set_level(jspdlog::level::warn);
    JSPDLOG_DEBUG(f.logger, {"v", next()}, "below the logger level {}", next());
    CHECK(evaluations == 0);

    // The same calls as plain member functions do evaluate the format arguments.
    f.logger.info("format argument {}", next());
    CHECK(evaluations == 1);
}

TEST_CASE("macros: a call that is on is written like the member function", "[macros]")
{
    const fixture f;
    evaluations = 0;
    const std::string text = "runtime";

    JSPDLOG_TRACE(f.logger, "plain");
    CHECK(f.last() == R"({"logger":"t","level":"trace","message":"plain"})");
    JSPDLOG_DEBUG(f.logger, "{} + {}", 1, 2);
    CHECK(f.last() == R"({"logger":"t","level":"debug","message":"1 + 2"})");
    JSPDLOG_INFO(f.logger, {"a", 1, "b", "x"});
    CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":"x"})");
    JSPDLOG_WARN(f.logger, {"v", next()}, "format {}", 7);
    CHECK(f.last() == R"({"logger":"t","level":"warning","v":1,"message":"format 7"})");
    JSPDLOG_WARN(f.logger, "format {}", next());
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"format 2"})");
    JSPDLOG_ERROR(f.logger, {"k", true}, text);
    CHECK(f.last() == R"({"logger":"t","level":"error","k":true,"message":"runtime"})");
    JSPDLOG_CRITICAL(f.logger, text);
    CHECK(f.last() == R"({"logger":"t","level":"critical","message":"runtime"})");
    JSPDLOG_INFO(f.logger, jspdlog::fields{"named", 1}, "with a fields object");
    CHECK(f.last() == R"({"logger":"t","level":"info","named":1,"message":"with a fields object"})");
    JSPDLOG_INFO(f.logger, {"v", [] { return 5; }});
    CHECK(f.last() == R"({"logger":"t","level":"info","v":5})");
    CHECK(f.sink->lines.size() == 9);
}

TEST_CASE("macros: JSPDLOG_LOG takes the level at run time and evaluates the logger and level once", "[macros]")
{
    const fixture f;
    int logger_evaluations = 0;
    int level_evaluations = 0;
    const auto logger = [&]() -> const jspdlog::json_logger & {
        ++logger_evaluations;
        return f.logger;
    };
    const auto level = [&] {
        ++level_evaluations;
        return jspdlog::level::warn;
    };

    JSPDLOG_LOG(logger(), level(), {"k", 1}, "x");
    CHECK(f.last() == R"({"logger":"t","level":"warning","k":1,"message":"x"})");
    CHECK(logger_evaluations == 1);
    CHECK(level_evaluations == 1);

    JSPDLOG_INFO(logger(), "y");
    CHECK(logger_evaluations == 2);
}

TEST_CASE("macros: a macro is one statement, also in an if without braces", "[macros]")
{
    const fixture f;
    for (const bool yes : {true, false})
    {
        // No braces on purpose: a macro that is not one statement would not compile or would bind the else wrongly,
        // and a macro built on if/else would make the if without else warn about a dangling else, which fails the
        // -Werror build. clang-format would add the braces, so it is switched off here.
        // clang-format off
        // NOLINTBEGIN(readability-braces-around-statements,google-readability-braces-around-statements)
        if (yes)
            JSPDLOG_INFO(f.logger, "yes");
        else
            JSPDLOG_INFO(f.logger, "no");
        if (yes)
            JSPDLOG_WARN(f.logger, "only yes");
        // NOLINTEND(readability-braces-around-statements,google-readability-braces-around-statements)
        // clang-format on
    }
    REQUIRE(f.sink->lines.size() == 3);
    CHECK(f.sink->lines[0] == R"({"logger":"t","level":"info","message":"yes"})");
    CHECK(f.sink->lines[1] == R"({"logger":"t","level":"warning","message":"only yes"})");
    CHECK(f.sink->lines[2] == R"({"logger":"t","level":"info","message":"no"})");
}

TEST_CASE("macros: a macro inside a lazy value of another macro", "[macros]")
{
    const fixture f;
    JSPDLOG_INFO(
        f.logger,
        {"v",
         [&f] {
             JSPDLOG_DEBUG(f.logger, "inner");
             return 1;
         }},
        "outer"
    );
    REQUIRE(f.sink->lines.size() == 2);
    CHECK(f.sink->lines[0] == R"({"logger":"t","level":"debug","message":"inner"})");
    CHECK(f.sink->lines[1] == R"({"logger":"t","level":"info","v":1,"message":"outer"})");

    // On one line too: the locals of the two macros must still differ, or GCC's -Wshadow fails the build.
    // clang-format off
    JSPDLOG_INFO(f.logger, {"v", [&f] { JSPDLOG_DEBUG(f.logger, "inner"); return 2; }}, "outer");
    // clang-format on
    REQUIRE(f.sink->lines.size() == 4);
    CHECK(f.sink->lines[3] == R"({"logger":"t","level":"info","v":2,"message":"outer"})");
}

TEST_CASE("macros: the source line of a one-line call is the line of the macro", "[macros]")
{
    auto options = test_support::deterministic_options();
    options.source.enabled = true;
    options.source.key = "src";
    const fixture f("t", options);

    JSPDLOG_WARN(f.logger, "where");
    const int line = __LINE__ - 1;
    const std::string expected = R"("line":)" + std::to_string(line) + ",";
    INFO(f.last());
    CHECK(f.last().find(expected) != std::string::npos);
    CHECK(f.last().find(R"("file":"test_macros.cpp")") != std::string::npos);
}

TEST_CASE("macros: a macro on at() records the given call site", "[macros]")
{
    auto options = test_support::deterministic_options();
    options.source.enabled = true;
    options.source.key = "src";
    const fixture f("t", options);
    const auto where = jspdlog::call_site::of("dir/elsewhere.cpp", 7, "caller");
    const std::string head = R"("src":{"file":"elsewhere.cpp","line":7,"function":"caller"},)";

    JSPDLOG_INFO(f.logger.at(where), "x");
    CHECK(f.last() == R"({"logger":"t","level":"info",)" + head + R"("message":"x"})");
    JSPDLOG_LOG(f.logger.at(where), jspdlog::level::warn, {"k", 1});
    CHECK(f.last() == R"({"logger":"t","level":"warning",)" + head + R"("k":1})");
    const auto located = f.logger.at(where);
    JSPDLOG_ERROR(located, {"k", 2}, "{}", "y");
    CHECK(f.last() == R"({"logger":"t","level":"error",)" + head + R"("k":2,"message":"y"})");
    CHECK(f.sink->lines.size() == 3);
}

TEST_CASE("macros: a macro on at() of a temporary logger writes through it", "[macros]")
{
    // The child ends with the expression that makes it, before the macro writes. AddressSanitizer reports a macro that
    // would still refer to it.
    auto options = test_support::deterministic_options();
    options.source.enabled = true;
    options.source.key = "src";
    const fixture f("t", options);
    const auto where = jspdlog::call_site::of("a.cpp", 1, "f");
    const std::string head = R"({"logger":"t","level":"info","src":{"file":"a.cpp","line":1,"function":"f"},)";

    JSPDLOG_INFO(f.logger.with({"child", std::string(64, 'c')}).at(where), "x");
    CHECK(f.last() == head + R"("child":")" + std::string(64, 'c') + R"(","message":"x"})");
    JSPDLOG_INFO(f.logger.with({"child", 1}), "y");
    CHECK(f.last().find(R"("child":1,"message":"y")") != std::string::npos);
    CHECK(f.sink->lines.size() == 2);
}

TEST_CASE("macros: a macro on at() below the level evaluates nothing", "[macros]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::warn);
    evaluations = 0;
    const jspdlog::call_site where;

    JSPDLOG_INFO(f.logger.at(where), {"v", next()}, "format argument {}", next());
    JSPDLOG_DEBUG(f.logger.with({"a", 1}).at(where), "{}", next());
    JSPDLOG_LOG(jspdlog::json_logger{}.at(where), jspdlog::level::critical, "{}", next());
    CHECK(evaluations == 0);
    CHECK(f.sink->lines.empty());

    JSPDLOG_WARN(f.logger.at(where), "{}", next());
    CHECK(evaluations == 1);
    CHECK(f.sink->lines.size() == 1);
}

TEST_CASE("macros: the logger argument may be anything that converts to a json_logger", "[macros]")
{
    fixture f;
    const auto reference = std::ref(f.logger);
    JSPDLOG_INFO(reference, "by reference wrapper");
    JSPDLOG_INFO(std::ref(f.logger), "by temporary reference wrapper");
    CHECK(f.sink->lines.size() == 2);
}

TEST_CASE("macros: a variable that only a macro uses is used", "[macros]")
{
    const fixture f;
    const int only_logged = 42;
    JSPDLOG_INFO(f.logger, {"v", only_logged});
    CHECK(f.last() == R"({"logger":"t","level":"info","v":42})");
}

namespace
{

// Owns a logger that it resets when it ends, like a temporary that a logger argument reaches through.
struct logger_holder
{
    explicit logger_holder(jspdlog::json_logger source)
        : logger_(std::move(source))
    {
    }
    logger_holder(const logger_holder &) = delete;
    logger_holder &operator=(const logger_holder &) = delete;
    ~logger_holder() { logger_ = jspdlog::json_logger{}; }

    const jspdlog::json_logger &logger() const { return logger_; }

private:
    jspdlog::json_logger logger_;
};

// Declares its own log, which hides json_logger::log. The macros still call json_logger::log.
struct derived_logger : jspdlog::json_logger
{
    using json_logger::json_logger;
    explicit derived_logger(const json_logger &base)
        : json_logger(base)
    {
    }

    template <typename... Args>
    void log(jspdlog::level /*lvl*/, Args &&.../*args*/) const noexcept
    {
        FAIL("the derived log must not be called");
    }
};

} // namespace

TEST_CASE("macros: a logger reached through a temporary lives until the call returns", "[macros]")
{
    const fixture f;
    JSPDLOG_INFO(logger_holder{f.logger}.logger(), "x");
    CHECK(f.sink->lines.size() == 1);
    JSPDLOG_LOG(logger_holder{f.logger}.logger(), jspdlog::level::warn, "y");
    CHECK(f.sink->lines.size() == 2);
    CHECK(f.last() == R"({"logger":"t","level":"warning","message":"y"})");
}

TEST_CASE("macros: an rvalue logger is not moved from", "[macros]")
{
    fixture f;
    const auto make_logger = [&f] { return f.logger; };
    JSPDLOG_INFO(make_logger(), "x");
    CHECK(f.sink->lines.size() == 1);

    // NOLINTNEXTLINE(performance-move-const-arg): the point is that the macro does not move from it
    JSPDLOG_INFO(std::move(f.logger), "y");
    CHECK(f.sink->lines.size() == 2);
    f.logger.info("z");
    CHECK(f.sink->lines.size() == 3);
}

TEST_CASE("macros: a class derived from json_logger logs through json_logger::log", "[macros]")
{
    const fixture f;
    const derived_logger derived{f.logger};
    JSPDLOG_INFO(derived, "x");
    CHECK(f.sink->lines.size() == 1);
}

TEST_CASE("macros: a std::error_code is an exception argument", "[macros]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::trace);
    const std::error_code ec(5, std::generic_category());
    JSPDLOG_ERROR(f.logger, ec, {"k", 1}, "failed");
    const std::string via_macro = f.last();
    f.logger.error(ec, {"k", 1}, "failed");
    CHECK(via_macro == f.last());
    CHECK(via_macro.find(R"("code":5,"category":"generic")") != std::string::npos);

    f.logger.set_level(jspdlog::level::off);
    f.sink->lines.clear();
    JSPDLOG_WARN(f.logger, ec, "dropped");
    JSPDLOG_LOG(f.logger, jspdlog::level::err, ec);
    CHECK(f.sink->lines.empty());
}
