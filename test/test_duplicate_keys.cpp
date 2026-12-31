// json_options::on_duplicate_key: which keys it reports, what the report holds, and that the line is written as it is.

#include <jspdlog/error_handler.h>
#include <jspdlog/jspdlog.h>
#include <jspdlog/testing.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using test_support::fixture;

namespace
{

// The keys reported since the last clear.
std::vector<std::string> &keys()
{
    static std::vector<std::string> list;
    return list;
}

// The deterministic options with a callback that records the key.
jspdlog::json_options recording_options()
{
    auto options = test_support::deterministic_options();
    options.on_duplicate_key = [](const jspdlog::duplicate_key &found) { keys().emplace_back(found.key); };
    return options;
}

} // namespace

TEST_CASE("duplicate keys: field keys that clash with header keys are reported", "[duplicate_keys]")
{
    keys().clear();
    auto opts = recording_options();
    opts.source.enabled = true;
    opts.source.key = "src";
    const fixture f("t", opts);

    SECTION("clean keys")
    {
        f.logger.with({"a", 1}).info({"b", 2}, "x");
        f.logger.info({"c", 3});
        CHECK(keys().empty());
    }
    SECTION("bound, reported when a line is written and not by with")
    {
        const auto child = f.logger.with({"level", "x"});
        CHECK(keys().empty());
        child.info("x");
        child.info("y");
        CHECK(keys() == std::vector<std::string>{"level", "level"});
    }
    SECTION("per call, for each reserved key")
    {
        f.logger.info({"logger", 1});
        f.logger.info({"message", 1}, "x");
        f.logger.info({"src", 1});
        CHECK(keys().size() == 3);
    }
    SECTION("per call, with a lazy value")
    {
        f.logger.info({"message", [] { return 1; }}, "x");
        f.logger.info({"ok", 1, "logger", [] { return 2; }});
        CHECK(keys().size() == 2);
    }
    SECTION("per call, with a fields object")
    {
        f.logger.info(jspdlog::fields{"level", 1});
        CHECK(keys().size() == 1);
    }
    SECTION("keys that are switched off are free to use")
    {
        f.logger.info({"timestamp", 1, "thread", 2});
        CHECK(keys().empty());
    }
    SECTION("a call without fields is not checked")
    {
        f.logger.info("x");
        CHECK(keys().empty());
    }
}

TEST_CASE("duplicate keys: a key that appears twice in a line is reported and written twice", "[duplicate_keys]")
{
    keys().clear();
    const fixture f("t", recording_options());
    const auto bound = f.logger.with({"a", 1, "b", 2});

    SECTION("a per-call key that is bound")
    {
        bound.info({"b", 20, "c", 3});
        CHECK(keys() == std::vector<std::string>{"b"});
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":2,"b":20,"c":3})");
        bound.info(jspdlog::fields{"a", 10});
        CHECK(keys().size() == 2);
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":2,"a":10})");
    }
    SECTION("a key that one braced list repeats")
    {
        f.logger.info({"x", 1, "y", 2, "x", 3});
        CHECK(keys().size() == 1);
        CHECK(f.last() == R"({"logger":"t","level":"info","x":1,"y":2,"x":3})");
    }
    SECTION("keys that are written alike are one key")
    {
        f.logger.info({"k\xFF", 1, "k\xFE", 2});
        CHECK(keys().size() == 1);
        const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"k\xEF\xBF\xBD\":1,\"k\xEF\xBF\xBD\":2}";
        CHECK(f.last() == expected);
    }
    SECTION("with() still merges, without a report")
    {
        bound.with({"b", 200, "c", 3}).info("m");
        CHECK(keys().empty());
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":200,"c":3,"message":"m"})");
    }
    SECTION("a key inside a value is not a key of the line")
    {
        bound.info({"inner", jspdlog::fields{"a", 1}});
        CHECK(keys().empty());
    }
}

TEST_CASE("duplicate keys: the keys of the sink that writes the line are checked, once per sink", "[duplicate_keys]")
{
    keys().clear();
    const auto first = std::make_shared<test_support::capture_sink>();
    const auto second = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_logger logger("t", {first, second}, recording_options());

    logger.info({"level", 1});
    CHECK(keys().size() == 2);

    // The logger never changes; renaming the level key of one sink settles its check.
    keys().clear();
    auto renamed = recording_options();
    renamed.level_key = "severity";
    jspdlog::install_json_formatter(*first, renamed);
    logger.info({"level", 1});
    CHECK(keys().size() == 1);
    jspdlog::install_json_formatter(*second, renamed);
    keys().clear();
    logger.info({"level", 1});
    CHECK(keys().empty());
    logger.info({"severity", 1});
    CHECK(keys().size() == 2);
}

TEST_CASE(
    "duplicate keys: the error key is reserved in a line with the exception of an exception call", "[duplicate_keys]"
)
{
    keys().clear();
    const fixture f("t", recording_options());
    const std::runtime_error ex("boom");
    const std::string error = R"("error":{"type":"std::runtime_error","message":"boom"})";
    const std::string head = R"({"logger":"t","level":"error",)";

    // The line is written as it is, with the key twice.
    SECTION("a bound field")
    {
        f.logger.with({"error", "none"}).error(ex, "x");
        CHECK(keys().size() == 1);
        const std::string expected = head + R"("error":"none",)" + error + R"(,"message":"x"})";
        CHECK(f.last() == expected);
    }
    SECTION("a field of the call, in a braced list or a fields object")
    {
        f.logger.error(ex, {"a", 1, "error", 2});
        CHECK(keys().size() == 1);
        const std::string braced = head + R"("a":1,"error":2,)" + error + "}";
        CHECK(f.last() == braced);
        f.logger.error(ex, jspdlog::fields{"error", 3});
        CHECK(keys().size() == 2);
        const std::string object = head + R"("error":3,)" + error + "}";
        CHECK(f.last() == object);
    }
    SECTION("a std::exception_ptr that holds nothing")
    {
        f.logger.error(std::exception_ptr{}, {"error", 1});
        CHECK(keys().size() == 1);
        CHECK(f.last() == head + R"("error":1,"error":null})");
    }
    SECTION("an exception as a value under the error key, next to the exception of the call")
    {
        f.logger.error(ex, {"error", ex});
        CHECK(keys().size() == 1);
    }
    SECTION("free in a line without the exception of an exception call")
    {
        f.logger.error({"error", 3});
        f.logger.error({"error", ex});
        f.logger.with({"error", "none"}).error("x");
        CHECK(keys().empty());
    }
    SECTION("free inside a value")
    {
        f.logger.with({"a", jspdlog::fields{"error", 1}}).error(ex, {"b", jspdlog::raw_json{R"({"error":2})"}});
        CHECK(keys().empty());
    }
}

TEST_CASE("duplicate keys: the error key of the sink is the one that is reserved", "[duplicate_keys]")
{
    keys().clear();
    auto opts = recording_options();
    opts.exception.key = "failure";
    const fixture f("t", opts);
    const std::runtime_error ex("boom");

    f.logger.error(ex, {"error", 1});
    CHECK(keys().empty());
    f.logger.error(ex, {"failure", 1});
    CHECK(keys().size() == 1);
}

TEST_CASE("duplicate keys: the keys of the static fields are reserved", "[duplicate_keys]")
{
    keys().clear();
    auto opts = recording_options();
    opts.static_fields = {"service.name", "checkout", "region", "eu"};
    const fixture f("t", opts);

    f.logger.info({"service", 1}, "x");
    CHECK(keys().empty());
    f.logger.with({"service.name", "other"}).info("x");
    CHECK(keys().size() == 1);
    f.logger.info({"region", "us"});
    CHECK(keys().size() == 2);
    f.logger.info(jspdlog::fields{"service.name", "other"});
    CHECK(keys().size() == 3);
}

TEST_CASE("duplicate keys: a field with a reserved key outside ASCII is reported", "[duplicate_keys]")
{
    keys().clear();
    auto opts = recording_options();
    opts.message_key = "zpr\xC3\xA1va";
    opts.static_fields = {"s\xEF\xBF\xBD", 1};
    const fixture f("t", opts);

    f.logger.info({"zprava", 1, "s", 2}, "x");
    CHECK(keys().empty());
    f.logger.info({"zpr\xC3\xA1va", 1}, "x");
    CHECK(keys().size() == 1);
    // An invalid byte in a braced list is written as U+FFFD, the same key as the static field's.
    f.logger.info({"s\xFF", 3});
    CHECK(keys().size() == 2);
}

TEST_CASE("duplicate keys: flat call site keys are reserved instead of the source key", "[duplicate_keys]")
{
    keys().clear();
    auto opts = recording_options();
    opts.source.enabled = true;
    opts.source.key = "src";
    opts.source.flat = true;
    const fixture f("t", opts);

    f.logger.info({"src", 1}); // source.key is not used in flat mode
    CHECK(keys().empty());
    f.logger.info({"file", 1});
    f.logger.info({"line", 1});
    f.logger.info({"function", 1});
    CHECK(keys().size() == 3);
}

TEST_CASE("duplicate keys: nothing is checked by default", "[duplicate_keys]")
{
    CHECK_FALSE(jspdlog::json_options{}.on_duplicate_key);
    auto opts = test_support::deterministic_options();
    CHECK(opts.on_duplicate_key); // the options for tests end the program
    opts.on_duplicate_key = nullptr;
    const fixture f("t", opts);
    f.logger.info({"level", 1, "a", 2, "a", 3});
    CHECK(f.last() == R"({"logger":"t","level":"info","level":1,"a":2,"a":3})");
}

TEST_CASE("duplicate keys: a report has the key, the logger and the call site", "[duplicate_keys]")
{
    std::vector<std::string> reports;
    auto opts = test_support::deterministic_options();
    opts.on_duplicate_key = [&reports](const jspdlog::duplicate_key &found) {
        reports.push_back(
            std::string(found.key) + "|" + std::string(found.logger) + "|" + found.where.file() + "|" +
            std::to_string(found.where.line()) + "|" + found.where.function()
        );
    };
    const fixture f("orders", opts);

    // Once per line, with the first key that repeats.
    f.logger.at(jspdlog::call_site::of("a.cpp", 7, "run")).info({"x", 1, "y", 2, "y", 3, "x", 4, "level", 5});
    CHECK(reports == std::vector<std::string>{"y|orders|a.cpp|7|run"});
    reports.clear();
    // A key that JSON escapes is reported as the line has it.
    f.logger.at(jspdlog::call_site::of("a.cpp", 8, "run")).info({"q\"", 1, "q\"", 2});
    CHECK(reports == std::vector<std::string>{R"(q\"|orders|a.cpp|8|run)"});
}

TEST_CASE("duplicate keys: a report of a line without a call site has empty strings", "[duplicate_keys]")
{
    std::vector<std::string> places;
    auto options = test_support::deterministic_options();
    options.on_duplicate_key = [&places](const jspdlog::duplicate_key &found) {
        std::string place = found.where.file();
        place.append("|").append(std::to_string(found.where.line())).append("|").append(found.where.function());
        places.push_back(place);
    };
    const auto [logger, sink] = jspdlog::testing::make_capture_logger("t", options);
    logger.at(jspdlog::call_site::of(nullptr, 0, nullptr)).info({"a", 1, "a", 2});
    logger.at(jspdlog::call_site::of("f.cpp", 0, "f")).info({"a", 1, "a", 2});
    logger.at(jspdlog::call_site::of("f.cpp", 7, nullptr)).info({"a", 1, "a", 2});
    CHECK(places == std::vector<std::string>{"|0|", "|0|", "f.cpp|7|"});
}

TEST_CASE("duplicate keys: a callback that throws drops the line and calls the error handler", "[duplicate_keys]")
{
    auto opts = test_support::deterministic_options();
    opts.on_duplicate_key = [](const jspdlog::duplicate_key & /*found*/) { throw std::runtime_error("twice"); };
    const fixture f("t", opts);
    std::vector<std::string> errors;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string &what) { errors.push_back(what); });

    f.logger.info({"a", 1, "a", 2});
    CHECK(f.sink->lines.empty());
    REQUIRE(errors.size() == 1);
    CHECK(errors.front().find("twice") != std::string::npos);
    f.logger.info({"a", 1});
    CHECK(f.last() == R"({"logger":"t","level":"info","a":1})");
}

TEST_CASE("duplicate keys: a cloned formatter keeps the callback", "[duplicate_keys]")
{
    keys().clear();
    const auto sink = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_formatter formatter(recording_options());
    sink->set_formatter(formatter.clone());
    const auto logger =
        jspdlog::json_logger::wrap(std::make_shared<spdlog::logger>("t", sink), jspdlog::keep_formatters);
    logger.info({"message", 1}, "x");
    CHECK(keys() == std::vector<std::string>{"message"});
}
