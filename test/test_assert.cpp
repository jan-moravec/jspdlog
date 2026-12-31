// Built into its own executable: it defines JSPDLOG_ASSERT before the header, which changes the inline checks.

#include <stdexcept>
#include <string>
#include <vector>

namespace
{
std::vector<std::string> &failures()
{
    static std::vector<std::string> list;
    return list;
}
} // namespace

#define JSPDLOG_ASSERT(cond, msg) static_cast<void>((cond) || (failures().emplace_back(msg), false))

#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

using test_support::fixture;

TEST_CASE("assert: field keys that clash with header keys are reported", "[assert]")
{
    failures().clear();
    auto opts = test_support::deterministic_options();
    opts.source.enabled = true;
    opts.source.key = "src";
    const fixture f("t", opts);

    SECTION("clean keys")
    {
        f.logger.with({"a", 1}).info({"b", 2}, "x");
        f.logger.info({"c", 3});
        CHECK(failures().empty());
    }
    SECTION("bound, reported when a line is written and not by with")
    {
        const auto child = f.logger.with({"level", "x"});
        CHECK(failures().empty());
        child.info("x");
        child.info("y");
        CHECK(failures().size() == 2);
        CHECK(failures().front() == "jspdlog: a key appears twice in the line");
    }
    SECTION("per call, for each reserved key")
    {
        f.logger.info({"logger", 1});
        f.logger.info({"message", 1}, "x");
        f.logger.info({"src", 1});
        CHECK(failures().size() == 3);
    }
    SECTION("per call, with a lazy value")
    {
        f.logger.info({"message", [] { return 1; }}, "x");
        f.logger.info({"ok", 1, "logger", [] { return 2; }});
        CHECK(failures().size() == 2);
    }
    SECTION("per call, with a fields object")
    {
        f.logger.info(jspdlog::fields{"level", 1});
        CHECK(failures().size() == 1);
    }
    SECTION("keys that are switched off are free to use")
    {
        f.logger.info({"timestamp", 1, "thread", 2});
        CHECK(failures().empty());
    }
    SECTION("a call without fields is not checked")
    {
        f.logger.info("x");
        CHECK(failures().empty());
    }
}

TEST_CASE("assert: a key that appears twice in a line is reported and written twice", "[assert]")
{
    failures().clear();
    const fixture f;
    const auto bound = f.logger.with({"a", 1, "b", 2});

    SECTION("a per-call key that is bound")
    {
        bound.info({"b", 20, "c", 3});
        CHECK(failures().size() == 1);
        CHECK(failures().front() == "jspdlog: a key appears twice in the line");
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":2,"b":20,"c":3})");
        bound.info(jspdlog::fields{"a", 10});
        CHECK(failures().size() == 2);
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":2,"a":10})");
    }
    SECTION("a key that one braced list repeats")
    {
        f.logger.info({"x", 1, "y", 2, "x", 3});
        CHECK(failures().size() == 1);
        CHECK(f.last() == R"({"logger":"t","level":"info","x":1,"y":2,"x":3})");
    }
    SECTION("keys that are written alike are one key")
    {
        f.logger.info({"k\xFF", 1, "k\xFE", 2});
        CHECK(failures().size() == 1);
        const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"k\xEF\xBF\xBD\":1,\"k\xEF\xBF\xBD\":2}";
        CHECK(f.last() == expected);
    }
    SECTION("with() still merges, without a report")
    {
        bound.with({"b", 200, "c", 3}).info("m");
        CHECK(failures().empty());
        CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"b":200,"c":3,"message":"m"})");
    }
    SECTION("a key inside a value is not a key of the line")
    {
        bound.info({"inner", jspdlog::fields{"a", 1}});
        CHECK(failures().empty());
    }
}

namespace
{

struct leaves_object_open
{
};
struct writes_nothing
{
};
struct writes_two_values
{
};
struct key_without_value
{
};

void jspdlog_serialize(jspdlog::json_writer &w, const leaves_object_open & /*unused*/)
{
    w.begin_object();
}
void jspdlog_serialize(jspdlog::json_writer & /*unused*/, const writes_nothing & /*unused*/) {}
void jspdlog_serialize(jspdlog::json_writer &w, const writes_two_values & /*unused*/)
{
    w.value(1);
    w.value(2);
}
void jspdlog_serialize(jspdlog::json_writer &w, const key_without_value & /*unused*/)
{
    w.begin_object();
    w.key("k");
    w.end_object();
}

} // namespace

TEST_CASE("assert: a serializer must write exactly one complete value", "[assert]")
{
    failures().clear();
    SECTION("a well-formed serializer")
    {
        jspdlog::fields f;
        f.insert("a", std::vector<int>{1, 2});
        CHECK(failures().empty());
    }
    SECTION("an object left open")
    {
        jspdlog::fields f;
        f.insert("a", leaves_object_open{});
        CHECK(failures().size() == 1);
    }
    SECTION("no value")
    {
        jspdlog::fields f;
        f.insert("a", writes_nothing{});
        CHECK(failures().size() == 1);
    }
    SECTION("two values")
    {
        jspdlog::fields f;
        f.insert("a", writes_two_values{});
        CHECK_FALSE(failures().empty());
    }
    SECTION("a key without a value")
    {
        jspdlog::fields f;
        f.insert("a", key_without_value{});
        CHECK_FALSE(failures().empty());
    }
}

namespace
{

struct throws_inside_object
{
};

void jspdlog_serialize(jspdlog::json_writer &w, const throws_inside_object & /*unused*/)
{
    w.begin_object();
    w.key("k");
    throw std::runtime_error("inside");
}

} // namespace

TEST_CASE("assert: a serializer that throws inside an object sets off no structure check", "[assert]")
{
    failures().clear();
    const fixture f;
    f.logger.info({"a", throws_inside_object{}, "b", throws_inside_object{}, "c", 3});
    CHECK(failures().empty());
    CHECK(
        f.last() == R"({"logger":"t","level":"info","a":"<jspdlog: serializer threw: inside>",)"
                    R"("b":"<jspdlog: serializer threw: inside>","c":3})"
    );
}

namespace
{

struct key_in_array
{
};
struct value_without_key
{
};
struct object_closed_as_array
{
};
struct array_closed_as_object
{
};
struct deep_mixed
{
};

void jspdlog_serialize(jspdlog::json_writer &w, const key_in_array & /*unused*/)
{
    w.begin_array();
    w.key("k");
    w.value(1);
    w.end_array();
}
void jspdlog_serialize(jspdlog::json_writer &w, const value_without_key & /*unused*/)
{
    w.begin_object();
    w.value(1);
    w.end_object();
}
void jspdlog_serialize(jspdlog::json_writer &w, const object_closed_as_array & /*unused*/)
{
    w.begin_object();
    w.end_array();
}
void jspdlog_serialize(jspdlog::json_writer &w, const array_closed_as_object & /*unused*/)
{
    w.begin_array();
    w.end_object();
}
void jspdlog_serialize(jspdlog::json_writer &w, const deep_mixed & /*unused*/)
{
    // Alternating kinds across the 64-bit word boundaries of the container stack.
    constexpr int LEVELS = jspdlog::json_writer::MAX_DEPTH;
    for (int i = 0; i < LEVELS; ++i)
    {
        if (i % 2 == 0)
        {
            w.begin_object();
            w.key("k");
        }
        else
        {
            w.begin_array();
        }
    }
    w.value(1);
    for (int i = LEVELS - 1; i >= 0; --i)
    {
        if (i % 2 == 0)
        {
            w.end_object();
        }
        else
        {
            w.end_array();
        }
    }
}

} // namespace

TEST_CASE("assert: objects and arrays must be used as what they were opened as", "[assert]")
{
    failures().clear();
    jspdlog::fields f;
    SECTION("a key inside an array")
    {
        f.insert("a", key_in_array{});
        CHECK(failures().size() == 1);
        CHECK(failures().front() == "jspdlog: key inside an array");
    }
    SECTION("a value without a key inside an object")
    {
        f.insert("a", value_without_key{});
        CHECK(failures().size() == 1);
        CHECK(failures().front() == "jspdlog: a value without a key in an object");
    }
    SECTION("an object closed as an array")
    {
        f.insert("a", object_closed_as_array{});
        CHECK_FALSE(failures().empty());
        CHECK(failures().front() == "jspdlog: end_array closes an object");
    }
    SECTION("an array closed as an object")
    {
        f.insert("a", array_closed_as_object{});
        CHECK_FALSE(failures().empty());
        CHECK(failures().front() == "jspdlog: end_object closes an array");
    }
    SECTION("nesting to the limit with both kinds is clean")
    {
        f.insert("a", deep_mixed{});
        CHECK(failures().empty());
    }
    SECTION("a container reuses the bit of a level that held another kind")
    {
        f.insert("a", std::vector<std::vector<int>>{{1}, {2}});
        f.insert("b", std::vector<jspdlog::fields>{jspdlog::fields{"x", 1}, jspdlog::fields{"y", 2}});
        CHECK(failures().empty());
    }
}

TEST_CASE("assert: the keys of the sink that writes the line are checked, once per sink", "[assert]")
{
    failures().clear();
    const auto first = std::make_shared<test_support::capture_sink>();
    const auto second = std::make_shared<test_support::capture_sink>();
    const jspdlog::json_logger logger("t", {first, second}, test_support::deterministic_options());

    logger.info({"level", 1});
    CHECK(failures().size() == 2);

    // The logger never changes; renaming the level key of one sink settles its check.
    failures().clear();
    auto renamed = test_support::deterministic_options();
    renamed.level_key = "severity";
    jspdlog::install_json_formatter(*first, renamed);
    logger.info({"level", 1});
    CHECK(failures().size() == 1);
    jspdlog::install_json_formatter(*second, renamed);
    failures().clear();
    logger.info({"level", 1});
    CHECK(failures().empty());
    logger.info({"severity", 1});
    CHECK(failures().size() == 2);
}

TEST_CASE("assert: the error key is reserved in a line with the exception of an exception call", "[assert]")
{
    failures().clear();
    const fixture f;
    const std::runtime_error ex("boom");
    const std::string error = R"("error":{"type":"std::runtime_error","message":"boom"})";
    const std::string head = R"({"logger":"t","level":"error",)";

    // The line is written as it is, with the key twice.
    SECTION("a bound field")
    {
        f.logger.with({"error", "none"}).error(ex, "x");
        CHECK(failures().size() == 1);
        const std::string expected = head + R"("error":"none",)" + error + R"(,"message":"x"})";
        CHECK(f.last() == expected);
    }
    SECTION("a field of the call, in a braced list or a fields object")
    {
        f.logger.error(ex, {"a", 1, "error", 2});
        CHECK(failures().size() == 1);
        const std::string braced = head + R"("a":1,"error":2,)" + error + "}";
        CHECK(f.last() == braced);
        f.logger.error(ex, jspdlog::fields{"error", 3});
        CHECK(failures().size() == 2);
        const std::string object = head + R"("error":3,)" + error + "}";
        CHECK(f.last() == object);
    }
    SECTION("a std::exception_ptr that holds nothing")
    {
        f.logger.error(std::exception_ptr{}, {"error", 1});
        CHECK(failures().size() == 1);
        CHECK(f.last() == head + R"("error":1,"error":null})");
    }
    SECTION("an exception as a value under the error key, next to the exception of the call")
    {
        f.logger.error(ex, {"error", ex});
        CHECK(failures().size() == 1);
    }
    SECTION("free in a line without the exception of an exception call")
    {
        f.logger.error({"error", 3});
        f.logger.error({"error", ex});
        f.logger.with({"error", "none"}).error("x");
        CHECK(failures().empty());
    }
    SECTION("free inside a value")
    {
        f.logger.with({"a", jspdlog::fields{"error", 1}}).error(ex, {"b", jspdlog::raw_json{R"({"error":2})"}});
        CHECK(failures().empty());
    }
}

TEST_CASE("assert: the error key of the sink is the one that is reserved", "[assert]")
{
    failures().clear();
    auto opts = test_support::deterministic_options();
    opts.exception.key = "failure";
    const fixture f("t", opts);
    const std::runtime_error ex("boom");

    f.logger.error(ex, {"error", 1});
    CHECK(failures().empty());
    f.logger.error(ex, {"failure", 1});
    CHECK(failures().size() == 1);
}

TEST_CASE("assert: the keys of the static fields are reserved", "[assert]")
{
    failures().clear();
    auto opts = test_support::deterministic_options();
    opts.static_fields = {"service.name", "checkout", "region", "eu"};
    const fixture f("t", opts);

    f.logger.info({"service", 1}, "x");
    CHECK(failures().empty());
    f.logger.with({"service.name", "other"}).info("x");
    CHECK(failures().size() == 1);
    f.logger.info({"region", "us"});
    CHECK(failures().size() == 2);
    f.logger.info(jspdlog::fields{"service.name", "other"});
    CHECK(failures().size() == 3);
}

TEST_CASE("assert: a field with a reserved key outside ASCII is reported", "[assert]")
{
    failures().clear();
    auto opts = test_support::deterministic_options();
    opts.message_key = "zpr\xC3\xA1va";
    opts.static_fields = {"s\xEF\xBF\xBD", 1};
    const fixture f("t", opts);

    f.logger.info({"zprava", 1, "s", 2}, "x");
    CHECK(failures().empty());
    f.logger.info({"zpr\xC3\xA1va", 1}, "x");
    CHECK(failures().size() == 1);
    // An invalid byte in a braced list is written as U+FFFD, the same key as the static field's.
    f.logger.info({"s\xFF", 3});
    CHECK(failures().size() == 2);
}

TEST_CASE("assert: a payload with another token is reported and escaped", "[assert]")
{
    failures().clear();
    const fixture f;
    // A payload as a json_logger of another module writes it: only the token differs.
    const std::string sizes = "0000000600000000";
    const std::string payload = "jspdlog:" + std::string(24, 'A') + "3" + sizes + R"(,"a":1"x")";

    f.logger.spdlog_logger()->info(payload);
    REQUIRE(failures().size() == 1);
    const std::string expected =
        "jspdlog: a payload with another module's token; pass the json_logger to that module or "
        "clone() it instead of wrap or a constructor on a shared sink";
    CHECK(failures().front() == expected);
    std::string line = R"({"logger":"t","level":"info","message":)";
    jspdlog::detail::append_json_quoted(line, payload);
    CHECK(f.last() == line + "}");
}

TEST_CASE("assert: a payload of another jspdlog version is reported and escaped", "[assert]")
{
    failures().clear();
    const fixture f;
    // A token followed by another version byte and by sizes, as a jspdlog with another layout writes it.
    const std::string payload = "jspdlog:" + std::string(24, 'A') + "N" + "000000060000000000000000" + R"(,"a":1"x")";

    f.logger.spdlog_logger()->info(payload);
    REQUIRE(failures().size() == 1);
    CHECK(
        failures().front() ==
        "jspdlog: a payload of another jspdlog version; every module of a process must use the same version"
    );
    std::string line = R"({"logger":"t","level":"info","message":)";
    jspdlog::detail::append_json_quoted(line, payload);
    CHECK(f.last() == line + "}");
}

TEST_CASE("assert: other messages that start like a token are not reported", "[assert]")
{
    failures().clear();
    const fixture f;
    const std::string token = "jspdlog:" + std::string(24, 'A');
    for (const std::string &message : {
             std::string("jspdlog: the disk is full"),
             std::string("jspdlog:"),
             token,
             token + "N",
             // A character that no token has.
             "jspdlog:" + std::string(24, ' ') + "G" + std::string(24, '0'),
             // Another version byte without sizes after it.
             token + "X" + std::string(16, 'z'),
             // The form of a token, followed by text that is not sizes.
             std::string("jspdlog:configuration_loaded_ok_ and more text after it"),
         })
    {
        f.logger.spdlog_logger()->info(message);
        INFO(message);
        CHECK(failures().empty());
    }
}

TEST_CASE("assert: flat call site keys are reserved instead of the source key", "[assert]")
{
    failures().clear();
    auto opts = test_support::deterministic_options();
    opts.source.enabled = true;
    opts.source.key = "src";
    opts.source.flat = true;
    const fixture f("t", opts);

    f.logger.info({"src", 1}); // source.key is not used in flat mode
    CHECK(failures().empty());
    f.logger.info({"file", 1});
    f.logger.info({"line", 1});
    f.logger.info({"function", 1});
    CHECK(failures().size() == 3);
}

TEST_CASE("assert: a null pointer as a field key is reported and written as \"null\"", "[assert]")
{
    failures().clear();
    const fixture f;
    char *mutable_key = nullptr;
    const char *const_key = nullptr;
    f.logger.info({mutable_key, 1});
    f.logger.info({const_key, 2});
    CHECK(f.last() == R"({"logger":"t","level":"info","null":2})");
    CHECK(failures().size() == 2);
}

// With consteval the same call does not compile, which compile_fail covers.
#ifndef __cpp_consteval
TEST_CASE("assert: an argument without a replacement field is reported where the check runs at run time", "[assert]")
{
    failures().clear();
    const fixture f;
    f.logger.info("user_id", 42);
    REQUIRE(failures().size() == 1);
    CHECK(failures().front() == "jspdlog: the format string has fewer {} than arguments; put typed values in fields");
}

TEST_CASE("assert: a message that used no argument says so in the line", "[assert]")
{
    const fixture f;
    const std::string head = R"({"logger":"t","level":"info",)";
    const std::string note = " <jspdlog: the format string has fewer {} than arguments>";

    f.logger.info("user_id", 42);
    CHECK(f.last() == head + R"("message":"user_id)" + note + R"("})");
    f.logger.info({"k", 1}, "user_id", 42, "x");
    CHECK(f.last() == head + R"("k":1,"message":"user_id)" + note + R"("})");
    // The value is as long as the two braces it replaces, so the lengths match while an argument is left over.
    f.logger.info("a {}", 42, 43);
    CHECK(f.last() == head + R"("message":"a 42)" + note + R"("})");

    // Lines without a note: every argument is used, also at equal length or through an explicit index.
    f.logger.info("a {}", 42);
    CHECK(f.last() == head + R"("message":"a 42"})");
    f.logger.info("a {1}", 42, 100);
    CHECK(f.last() == head + R"("message":"a 100"})");
    // Not found: some arguments are used, and the length differs.
    f.logger.info("a {} b", 1, 2);
    CHECK(f.last() == head + R"("message":"a 1 b"})");
    f.logger.info("{{}}", 1);
    CHECK(f.last() == head + R"("message":"{}"})");
    failures().clear();
}
#endif

#if JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT && !JSPDLOG_DETAIL_STD_FORMAT
TEST_CASE("assert: a runtime format string may leave arguments out", "[assert]")
{
    failures().clear();
    const fixture f;
    f.logger.info(spdlog::fmt_lib::runtime("user_id"), 42);
    CHECK(f.last() == R"({"logger":"t","level":"info","message":"user_id"})");
    CHECK(failures().empty());
}
#endif
