// Exceptions as a field value, the exception-first call forms of every level and of log(), nested causes and type
// names.

#include <jspdlog/jspdlog.h>
#include <jspdlog/presets.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <exception>
#include <filesystem>
#include <ios>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <vector>

using jspdlog::fields;
using test_support::fixture;

namespace jspdlog_test
{

// The types with a NOLINT below are outside an anonymous namespace, because their logged type names are checked, and
// the name of an anonymous namespace differs between compilers.

// A user type in a named namespace, whose type name is the same on every compiler.
struct payment_error : std::runtime_error // NOLINT(misc-use-internal-linkage): its type name is checked
{
    using std::runtime_error::runtime_error;
};

// A user type that is also a std::nested_exception, as std::throw_with_nested expects such types to be. Built outside a
// handler, it holds no cause.
// NOLINTNEXTLINE(misc-use-internal-linkage,misc-multiple-inheritance): its type name is checked; the mix is the point
struct wrapped_error : std::runtime_error, std::nested_exception
{
    using std::runtime_error::runtime_error;
};

namespace
{

// Counts how often its message is read, to show that a disabled level computes nothing.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): counted by what()
int what_calls = 0;
struct counting_error : std::runtime_error
{
    using std::runtime_error::runtime_error;
    [[nodiscard]] const char *what() const noexcept override
    {
        ++what_calls;
        return std::runtime_error::what();
    }
};

} // namespace

// An exception type with its own JSON form, which must win over the exception form. Its type name is checked.
struct my_error : std::runtime_error // NOLINT(misc-use-internal-linkage): its type name is checked
{
    using std::runtime_error::runtime_error;
};

} // namespace jspdlog_test

template <>
struct jspdlog::serializer<jspdlog_test::my_error>
{
    static void write(jspdlog::json_writer &w, const jspdlog_test::my_error &e)
    {
        w.begin_object();
        w.member("custom", std::string{e.what()});
        w.end_object();
    }
};

using test_support::throws_when_formatted;

namespace
{

// The line of an exception under the default keys, up to and including the closing brace of the exception.
std::string error_object(const std::string &type, const std::string &message)
{
    return R"("error":{"type":")" + type + R"(","message":")" + message + R"("})";
}

// The type name that a thrown exception gets, as logged.
template <typename Ex>
std::string logged_type(const Ex &ex)
{
    const fixture f;
    f.logger.error(ex);
    const std::string line = f.last();
    const std::string head = R"({"logger":"t","level":"error","error":{"type":")";
    REQUIRE(line.compare(0, head.size(), head) == 0);
    return line.substr(head.size(), line.find('"', head.size()) - head.size());
}

} // namespace

TEST_CASE(
    "exceptions: the call form writes the exception under exception.key, after the other per-call fields",
    "[exceptions]"
)
{
    const fixture f;
    const std::runtime_error ex("boom");
    f.logger.error(ex, {"host", "db1"}, "connect failed");
    const std::string expected = std::string(R"({"logger":"t","level":"error","host":"db1",)") +
                                 error_object("std::runtime_error", "boom") + R"(,"message":"connect failed"})";
    CHECK(f.last() == expected);
}

TEST_CASE("exceptions: nested causes are written as a chain", "[exceptions]")
{
    const fixture f;
    try
    {
        try
        {
            throw std::runtime_error("inner");
        }
        catch (...)
        {
            std::throw_with_nested(std::logic_error("outer"));
        }
    }
    catch (const std::exception &ex)
    {
        f.logger.error(ex);
    }
    const std::string expected =
        R"({"logger":"t","level":"error","error":{"type":"std::logic_error","message":"outer",)"
        R"("cause":{"type":"std::runtime_error","message":"inner"}}})";
    CHECK(f.last() == expected);
}

// clang 23 on Windows, with the MSVC standard library, crashes inside std::throw_with_nested and std::rethrow_if_nested
// for chains of two or more causes, in a program that does not use jspdlog. The chain depth is covered by the other
// toolchains.
#if !(defined(_WIN32) && defined(__clang__))
namespace
{

// Throws an exception that has a chain of n nested causes below it.
// NOLINTNEXTLINE(misc-no-recursion): the recursion builds a chain of n causes
[[noreturn]] void throw_chain(int n)
{
    try
    {
        if (n == 0)
        {
            throw std::runtime_error("root");
        }
        throw_chain(n - 1);
    }
    catch (...)
    {
        std::throw_with_nested(std::runtime_error("level" + std::to_string(n)));
    }
}

std::size_t count_of(const std::string &text, const std::string &part)
{
    std::size_t n = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size()))
    {
        ++n;
    }
    return n;
}

} // namespace

TEST_CASE("exceptions: a chain is cut at the maximum depth", "[exceptions]")
{
    const fixture f;
    try
    {
        throw_chain(12);
    }
    catch (const std::exception &ex)
    {
        f.logger.error(ex);
    }
    CHECK(count_of(f.last(), R"("cause")") == static_cast<std::size_t>(jspdlog::detail::MAX_EXCEPTION_DEPTH));
    CHECK(jspdlog::detail::MAX_EXCEPTION_DEPTH == 8);
    CHECK(f.last().find("root") == std::string::npos);

    try
    {
        throw_chain(3);
    }
    catch (const std::exception &ex)
    {
        f.logger.error(ex);
    }
    CHECK(count_of(f.last(), R"("cause")") == 4); // level2, level1, level0 and the root
    CHECK(f.last().find(R"("message":"root")") != std::string::npos);
}
#endif

TEST_CASE("exceptions: a cause that is not a std::exception is unknown", "[exceptions]")
{
    const fixture f;
    try
    {
        try
        {
            throw 42; // NOLINT(bugprone-std-exception-baseclass): a cause that is not a std::exception
        }
        catch (...)
        {
            std::throw_with_nested(std::runtime_error("wrapper"));
        }
    }
    catch (const std::exception &ex)
    {
        f.logger.error(ex);
    }
    const std::string expected =
        R"({"logger":"t","level":"error","error":{"type":"std::runtime_error","message":"wrapper",)"
        R"("cause":{"type":"unknown"}}})";
    CHECK(f.last() == expected);
}

TEST_CASE("exceptions: a nested exception that holds no cause is written without one", "[exceptions]")
{
    // std::rethrow_if_nested calls std::terminate for these, because their nested_ptr is null.
    const fixture f;
    SECTION("std::throw_with_nested outside a handler")
    {
        try
        {
            std::throw_with_nested(std::runtime_error("alone"));
        }
        catch (const std::exception &ex)
        {
            f.logger.error(ex);
        }
        CHECK(
            f.last() ==
            std::string(R"({"logger":"t","level":"error",)") + error_object("std::runtime_error", "alone") + "}"
        );
    }
    SECTION("a user type derived from std::nested_exception, built outside a handler")
    {
        const jspdlog_test::wrapped_error ex("alone");
        f.logger.error({"e", ex});
        CHECK(
            f.last() == R"({"logger":"t","level":"error","e":{"type":"jspdlog_test::wrapped_error","message":"alone"}})"
        );
    }
}

TEST_CASE("exceptions: the same type name on every compiler", "[exceptions]")
{
    CHECK(logged_type(std::runtime_error("x")) == "std::runtime_error");
    CHECK(logged_type(std::logic_error("x")) == "std::logic_error");
    CHECK(logged_type(std::out_of_range("x")) == "std::out_of_range");
    CHECK(logged_type(std::system_error(std::make_error_code(std::errc::connection_refused))) == "std::system_error");
    CHECK(logged_type(jspdlog_test::payment_error("x")) == "jspdlog_test::payment_error");
    CHECK(logged_type(std::bad_alloc()) == "std::bad_alloc");
}

TEST_CASE("exceptions: type names are normalized", "[exceptions]")
{
    using jspdlog::detail::normalize_type_name;
    CHECK(normalize_type_name("class std::runtime_error", false) == "std::runtime_error");
    CHECK(normalize_type_name("struct app::err", false) == "app::err");
    CHECK(normalize_type_name("std::__1::system_error", false) == "std::system_error");
    CHECK(normalize_type_name("std::_Nested_exception<std::logic_error>", true) == "std::logic_error");
    CHECK(normalize_type_name("class std::_Nested_exception<class std::logic_error>", true) == "std::logic_error");
    CHECK(normalize_type_name("std::__1::__nested<std::__1::logic_error>", true) == "std::logic_error");
    // Only the library's wrapper is unwrapped, and only for an exception that is a nested_exception.
    CHECK(normalize_type_name("app::tmpl<int>", true) == "app::tmpl<int>");
    CHECK(
        normalize_type_name("std::_Nested_exception<std::logic_error>", false) ==
        "std::_Nested_exception<std::logic_error>"
    );
}

TEST_CASE("exceptions: an exception is a value type, and the call forms match it", "[exceptions]")
{
    const fixture f;
    const std::runtime_error ex("boom");
    f.logger.error({"host", "db1", "error", ex}, "connect failed");
    const std::string by_value = f.last();
    f.logger.error(ex, {"host", "db1"}, "connect failed");
    CHECK(f.last() == by_value);
    f.logger.error(fields{"error", ex});
    const std::string by_fields = f.last();
    f.logger.error(ex);
    CHECK(f.last() == by_fields);
}

TEST_CASE("exceptions: every form on every level and on log()", "[exceptions]")
{
    const fixture f;
    const std::runtime_error ex("boom");
    const fields named{"k", 1};
    const std::string text = "a 7";

    const auto check_level = [&](jspdlog::level lvl,
                                 const auto &call_plain,
                                 const auto &call_fmt,
                                 const auto &call_str,
                                 const auto &call_fields,
                                 const auto &call_fields_fmt,
                                 const auto &call_fields_str) {
        f.logger.log(lvl, {"error", ex});
        const std::string none = f.last();
        call_plain();
        CHECK(f.last() == none);

        f.logger.log(lvl, {"error", ex}, "a 7");
        const std::string with_message = f.last();
        call_fmt();
        CHECK(f.last() == with_message);
        call_str();
        CHECK(f.last() == with_message);

        f.logger.log(lvl, {"k", 1, "error", ex});
        const std::string with_fields = f.last();
        call_fields();
        CHECK(f.last() == with_fields);

        f.logger.log(lvl, {"k", 1, "error", ex}, "a 7");
        const std::string with_both = f.last();
        call_fields_fmt();
        CHECK(f.last() == with_both);
        call_fields_str();
        CHECK(f.last() == with_both);
    };

#define JSPDLOG_TEST_EXCEPTION_LEVEL(name, lvl)                                                                        \
    check_level(                                                                                                       \
        lvl,                                                                                                           \
        [&] { f.logger.name(ex); },                                                                                    \
        [&] { f.logger.name(ex, "a {}", 7); },                                                                         \
        [&] { f.logger.name(ex, std::string{"a 7"}); },                                                                \
        [&] { f.logger.name(ex, {"k", 1}); },                                                                          \
        [&] { f.logger.name(ex, {"k", 1}, "a {}", 7); },                                                               \
        [&] { f.logger.name(ex, named, std::string{"a 7"}); }                                                          \
    )
    JSPDLOG_TEST_EXCEPTION_LEVEL(trace, jspdlog::level::trace);
    JSPDLOG_TEST_EXCEPTION_LEVEL(debug, jspdlog::level::debug);
    JSPDLOG_TEST_EXCEPTION_LEVEL(info, jspdlog::level::info);
    JSPDLOG_TEST_EXCEPTION_LEVEL(warn, jspdlog::level::warn);
    JSPDLOG_TEST_EXCEPTION_LEVEL(error, jspdlog::level::err);
    JSPDLOG_TEST_EXCEPTION_LEVEL(critical, jspdlog::level::critical);
#undef JSPDLOG_TEST_EXCEPTION_LEVEL

    // log() takes the same forms with the level first.
    const jspdlog::level lvl = jspdlog::level::warn;
    const auto same = [&](const auto &via_log, const auto &via_value) {
        via_log();
        const std::string a = f.last();
        via_value();
        CHECK(a == f.last());
    };
    same([&] { f.logger.log(lvl, ex); }, [&] { f.logger.warn({"error", ex}); });
    same([&] { f.logger.log(lvl, ex, "a {}", 7); }, [&] { f.logger.warn({"error", ex}, "a 7"); });
    same([&] { f.logger.log(lvl, ex, text); }, [&] { f.logger.warn({"error", ex}, text); });
    same([&] { f.logger.log(lvl, ex, named); }, [&] { f.logger.warn({"k", 1, "error", ex}); });
    same([&] { f.logger.log(lvl, ex, {"k", 1}, "a {}", 7); }, [&] { f.logger.warn({"k", 1, "error", ex}, "a 7"); });
    same([&] { f.logger.log(lvl, ex, {"k", 1}, text); }, [&] { f.logger.warn({"k", 1, "error", ex}, text); });
}

TEST_CASE("exceptions: a single exception, a temporary and a named fields object compile", "[exceptions]")
{
    const fixture f;
    f.logger.error(std::runtime_error("x"));
    const std::string expected =
        std::string(R"({"logger":"t","level":"error",)") + error_object("std::runtime_error", "x") + "}";
    CHECK(f.last() == expected);

    const fields named{"k", 1};
    const std::runtime_error ex("y");
    f.logger.error(ex, named);
    const std::string with_named =
        std::string(R"({"logger":"t","level":"error","k":1,)") + error_object("std::runtime_error", "y") + "}";
    CHECK(f.last() == with_named);
    f.logger.error(ex, named, "m");
    const std::string with_message = std::string(R"({"logger":"t","level":"error","k":1,)") +
                                     error_object("std::runtime_error", "y") + R"(,"message":"m"})";
    CHECK(f.last() == with_message);
}

TEST_CASE("exceptions: a disabled level computes nothing", "[exceptions]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::err);
    jspdlog_test::what_calls = 0;
    const jspdlog_test::counting_error ex("boom");

    f.logger.info(ex);
    f.logger.info(ex, "message {}", 1);
    f.logger.info(ex, {"k", 1}, "message");
    f.logger.info({"error", ex}, "message");
    f.logger.log(jspdlog::level::debug, ex);
    CHECK(jspdlog_test::what_calls == 0);
    CHECK(f.sink->lines.empty());

    f.logger.error(ex);
    CHECK(jspdlog_test::what_calls == 1);
    f.logger.error({"error", ex});
    CHECK(jspdlog_test::what_calls == 2);
}

TEST_CASE("exceptions: a lazy value in an exception form runs only when the line is written", "[exceptions]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::err);
    const std::runtime_error ex("boom");
    int runs = 0;
    f.logger.info(ex, {"lazy", [&] { return ++runs; }}, "x");
    CHECK(runs == 0);
    f.logger.error(ex, {"lazy", [&] { return ++runs; }}, "x");
    CHECK(runs == 1);
    CHECK(f.last().find(R"("lazy":1)") != std::string::npos);
}

// A field with the error key in a line with the exception of an exception call writes the key twice, which debug builds
// report: see test_assert.cpp.
TEST_CASE("exceptions: the exception comes after the fields of the line", "[exceptions]")
{
    const fixture f;
    const std::runtime_error ex("boom");
    const std::string error = error_object("std::runtime_error", "boom");
    const std::string head = R"({"logger":"t","level":"error",)";
    const auto child = f.logger.with({"a", 1}).with({"b", 2});

    child.error(ex, "x");
    const std::string bound_only = head + R"("a":1,"b":2,)" + error + R"(,"message":"x"})";
    CHECK(f.last() == bound_only);
    // The exception follows all fields, those of the call included.
    const std::string both = head + R"("a":1,"b":2,"c":3,"d":4,)" + error + R"(,"message":"x"})";
    child.error(ex, {"c", 3, "d", 4}, "x");
    CHECK(f.last() == both);
    child.error(ex, fields{"c", 3, "d", 4}, "x");
    CHECK(f.last() == both);
    const std::string unbound = head + R"("c":3,)" + error + R"(,"message":"x"})";
    f.logger.error(ex, {"c", 3}, "x");
    CHECK(f.last() == unbound);
    f.logger.error(ex, fields{"c", 3}, "x");
    CHECK(f.last() == unbound);
}

TEST_CASE("exceptions: a field with the error key stays in a line without an exception call", "[exceptions]")
{
    const fixture f;
    f.logger.with({"a", 1, "error", "none"}).error("x");
    CHECK(f.last() == R"({"logger":"t","level":"error","a":1,"error":"none","message":"x"})");
}

TEST_CASE("exceptions: the error key inside a value is not the error key of the line", "[exceptions]")
{
    const fixture f;
    const std::runtime_error ex("boom");
    const std::vector<std::string> list{"]", R"(,"error":1)"};
    f.logger.with({"inner", fields{"error", 0}})
        .error(ex, {"raw", jspdlog::raw_json{R"( {"error": [1, "}"]} )"}, "list", list}, "x");
    // MSVC 19.44 mis-stringifies raw strings with backslashes inside Catch2 macros.
    const std::string expected = std::string(R"({"logger":"t","level":"error","inner":{"error":0},)") +
                                 R"("raw": {"error": [1, "}"]} ,"list":["]",",\"error\":1"],)" +
                                 error_object("std::runtime_error", "boom") + R"(,"message":"x"})";
    CHECK(f.last() == expected);
}

TEST_CASE("exceptions: a null std::exception_ptr is null and a current exception is written", "[exceptions]")
{
    const fixture f;
    f.logger.info({"e", std::exception_ptr{}});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":null})");

    try
    {
        throw 42; // NOLINT(bugprone-std-exception-baseclass): a cause that is not a std::exception
    }
    catch (...)
    {
        f.logger.info({"e", std::current_exception()});
    }
    CHECK(f.last() == R"({"logger":"t","level":"info","e":{"type":"unknown"}})");

    try
    {
        throw std::runtime_error("boom");
    }
    catch (...)
    {
        f.logger.info({"e", std::current_exception()});
    }
    const std::string expected =
        std::string(R"({"logger":"t","level":"info","e":{"type":"std::runtime_error","message":"boom"}})");
    CHECK(f.last() == expected);
}

TEST_CASE("exceptions: a serializer of a user type wins over the exception form", "[exceptions]")
{
    const fixture f;
    const jspdlog_test::my_error ex("mine");
    f.logger.info({"e", ex});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":{"custom":"mine"}})");
    // The call forms use the exception form of the logger, which is a different path.
    f.logger.error(ex);
    CHECK(f.last().find(R"("type":"jspdlog_test::my_error")") != std::string::npos);
}

TEST_CASE("exceptions: the options name the keys of the exception of a call", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.key = "exception";
    opts.exception.type = "kind";
    opts.exception.message = "text";
    opts.exception.cause = "why";
    const fixture f("t", opts);
    const std::runtime_error ex("boom");
    f.logger.error(ex, {"k", 1});
    CHECK(
        f.last() == R"({"logger":"t","level":"error","k":1,"exception":{"kind":"std::runtime_error","text":"boom"}})"
    );

    // A child sees the same keys.
    f.logger.with({"a", 1}).error(ex);
    CHECK(
        f.last() == R"({"logger":"t","level":"error","a":1,"exception":{"kind":"std::runtime_error","text":"boom"}})"
    );
    // An exception that is a field value has the fixed keys, however it gets into the line.
    const std::string object = R"({"type":"std::runtime_error","message":"boom"})";
    const std::string value = R"({"logger":"t","level":"info","e":)" + object + "}";
    f.logger.info({"e", ex});
    CHECK(f.last() == value);
    f.logger.info(fields{"e", ex});
    CHECK(f.last() == value);
    f.logger.with({"e", ex}).info(fields{});
    CHECK(f.last() == value);
    f.logger.info({"e", [&] { return std::make_exception_ptr(ex); }});
    CHECK(f.last() == value);
    f.logger.info({"e", [&] { return fields{"inner", ex}; }});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":{"inner":)" + object + "}}");
    f.logger.info({"e", std::vector<std::optional<std::runtime_error>>{ex, std::nullopt}});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":[)" + object + ",null]}");
    try
    {
        throw 42; // NOLINT(bugprone-std-exception-baseclass): an exception that is not a std::exception
    }
    catch (...)
    {
        f.logger.info({"e", std::current_exception()});
    }
    CHECK(f.last() == R"({"logger":"t","level":"info","e":{"type":"unknown"}})");
}

TEST_CASE("exceptions: the cause key of the call is renamed at every depth", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.cause = "caused_by";
    const fixture f("t", opts);
    try
    {
        try
        {
            try
            {
                throw 42; // NOLINT(bugprone-std-exception-baseclass): a cause that is not a std::exception
            }
            catch (...)
            {
                std::throw_with_nested(std::runtime_error("middle"));
            }
        }
        catch (...)
        {
            std::throw_with_nested(std::logic_error("outer"));
        }
    }
// clang 23 on Windows crashes in std::rethrow_if_nested for chains of two or more causes, see above.
#if !(defined(_WIN32) && defined(__clang__))
    catch (const std::exception &ex)
    {
        const std::string object =
            R"({"type":"std::logic_error","message":"outer","caused_by":{"type":"std::runtime_error",)"
            R"("message":"middle","caused_by":{"type":"unknown"}}})";
        f.logger.error(ex);
        CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + object + "}");
        const std::string value =
            R"({"type":"std::logic_error","message":"outer","cause":{"type":"std::runtime_error",)"
            R"("message":"middle","cause":{"type":"unknown"}}})";
        f.logger.error({"e", ex});
        CHECK(f.last() == R"({"logger":"t","level":"error","e":)" + value + "}");
        const fields holder{"e", ex};
        CHECK(holder.to_json() == R"({"e":)" + value + "}");
    }
#else
    catch (const std::exception &)
    {
    }
#endif
}

namespace
{

// A type whose serializer writes an exception it holds.
struct failure_report
{
    std::runtime_error error;
};

void jspdlog_serialize(jspdlog::json_writer &w, const failure_report &r)
{
    w.begin_object();
    w.member("failure", r.error);
    w.end_object();
}

// A type whose serializer builds text with a writer of its own and passes it on as raw JSON.
struct prebuilt_report
{
    std::runtime_error error;
};

void jspdlog_serialize(jspdlog::json_writer &w, const prebuilt_report &r)
{
    spdlog::memory_buf_t buffer;
    jspdlog::json_writer own(buffer);
    own.value(r.error);
    const std::string text(buffer.data(), buffer.size());
    w.raw(text);
}

} // namespace

TEST_CASE("exceptions: nested fields and serializers write the fixed keys", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.type = "kind";
    const fixture f("t", opts);
    const std::runtime_error ex("boom");
    const std::string object = R"({"type":"std::runtime_error","message":"boom"})";

    const fields inner{"e", ex};
    const fields middle{"inner", inner};
    const fields outer{"middle", middle};
    const std::string nested = R"({"middle":{"inner":{"e":)" + object + "}}}";
    f.logger.info({"outer", outer});
    CHECK(f.last() == R"({"logger":"t","level":"info","outer":)" + nested + "}");
    f.logger.info(fields{"outer", outer});
    CHECK(f.last() == R"({"logger":"t","level":"info","outer":)" + nested + "}");
    // So do merged and bound fields.
    fields merged{"a", 1};
    merged.update(inner);
    f.logger.with(merged).info("x");
    CHECK(f.last() == R"({"logger":"t","level":"info","a":1,"e":)" + object + R"(,"message":"x"})");

    f.logger.info({"r", failure_report{ex}});
    CHECK(f.last() == R"({"logger":"t","level":"info","r":{"failure":)" + object + "}}");

    // So does text that a serializer makes with a writer of its own.
    f.logger.info({"r", prebuilt_report{ex}});
    CHECK(f.last() == R"({"logger":"t","level":"info","r":)" + object + "}");
}

TEST_CASE("exceptions: a writer of your own and to_json write the default keys", "[exceptions]")
{
    const std::runtime_error ex("boom");
    const std::string object = R"({"type":"std::runtime_error","message":"boom"})";

    spdlog::memory_buf_t buffer;
    jspdlog::json_writer w(buffer);
    w.value(ex);
    const std::string text(buffer.data(), buffer.size());
    CHECK(text == object);

    const fields inner{"e", ex};
    CHECK(inner.to_json() == R"({"e":)" + object + "}");
    const fields outer{"inner", inner, "n", 1};
    CHECK(outer.to_json() == R"({"inner":{"e":)" + object + R"(},"n":1})");

    spdlog::memory_buf_t nested_buffer;
    jspdlog::json_writer n(nested_buffer);
    n.value(outer);
    const std::string nested(nested_buffer.data(), nested_buffer.size());
    CHECK(nested == outer.to_json());

    fields cleared = inner;
    cleared.clear();
    CHECK(cleared.to_json() == "{}");
}

// Only the standard library of MSVC declares what() without noexcept, so only there can writing an exception throw
// something else than std::bad_alloc.
#ifdef _MSVC_STL_VERSION
namespace
{

struct throwing_what : std::exception
{
    // NOLINTNEXTLINE(bugprone-exception-escape): the point of the test
    const char *what() const override { throw std::runtime_error("what failed"); }
};

} // namespace

TEST_CASE("exceptions: an exception whose writing throws keeps the line", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.type = "kind";
    const fixture f("t", opts);
    int errors = 0;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string & /*message*/) { ++errors; });
    const std::string expected = R"({"logger":"t","level":"error","a":1,"b":2,)"
                                 R"("error":{"kind":"<jspdlog: exception writer threw>"},"message":"m"})";

    f.logger.with({"a", 1}).error(throwing_what{}, {"b", 2}, "m");
    CHECK(f.last() == expected);
    f.logger.with({"a", 1}).error(std::make_exception_ptr(throwing_what{}), {"b", 2}, "m");
    CHECK(f.last() == expected);
    // As a field value it is a value that threw.
    f.logger.error({"e", throwing_what{}});
    CHECK(f.last() == R"({"logger":"t","level":"error","e":"<jspdlog: serializer threw: what failed>"})");
    CHECK(errors == 0);
}
#endif

TEST_CASE("exceptions: the call exception and a value of it, under every preset", "[exceptions]")
{
    std::exception_ptr nested;
    try
    {
        try
        {
            throw 42; // NOLINT(bugprone-std-exception-baseclass): a cause that is not a std::exception
        }
        catch (...)
        {
            std::throw_with_nested(std::runtime_error("outer"));
        }
    }
    catch (...)
    {
        nested = std::current_exception();
    }
    const std::string value = R"({"type":"std::runtime_error","message":"outer","cause":{"type":"unknown"}})";

    for (auto options : {
             jspdlog::json_options{},
             jspdlog::presets::ecs(),
             jspdlog::presets::gcp(),
             jspdlog::presets::datadog(),
             jspdlog::presets::otel(),
         })
    {
        options.timestamp.key = std::nullopt;
        options.logger_key = std::nullopt;
        options.process_key = std::nullopt;
        options.thread_key = std::nullopt;
        options.level_key = std::nullopt;
        options.severity_key = std::nullopt;
        const fixture f("t", options);
        // The members of the call's exception have the names of the options.
        std::string type = R"(")";
        type.append(options.exception.type).append(R"(":)");
        std::string key = R"(")";
        key.append(options.exception.key).append(R"(":)");
        std::string call = key;
        call.append("{").append(type).append(R"("std::runtime_error",")").append(options.exception.message);
        call.append(R"(":"outer",")").append(options.exception.cause).append(R"(":{)").append(type);
        call.append(R"("unknown"}})");
        INFO(call);

        // The exception of the call follows a value of it, whether that value is a field of the call or bound.
        std::string last = R"({"e":)";
        last.append(value).append(",").append(call).append("}");
        f.logger.error(nested, {"e", nested});
        CHECK(f.last() == last);
        f.logger.with({"e", nested}).error(nested);
        CHECK(f.last() == last);

        std::string none = "{";
        none.append(key).append("null}");
        f.logger.error(std::exception_ptr{});
        CHECK(f.last() == none);

        std::string unknown = "{";
        unknown.append(key).append("{").append(type).append(R"("unknown"}})");
        f.logger.error(std::make_exception_ptr(42));
        CHECK(f.last() == unknown);
    }
}

TEST_CASE("exceptions: a formatter that throws in an exception form leaves a placeholder", "[exceptions]")
{
    const fixture f;
    int errors = 0;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string & /*msg*/) { ++errors; });
    const std::runtime_error ex("boom");
    const std::string head = R"({"logger":"t","level":"error",)";
    const std::string tail = error_object("std::runtime_error", "boom") +
                             R"(,"message":"<jspdlog: message format threw: formatter failed>"})";

    f.logger.error(ex, "value {}", throws_when_formatted{});
    CHECK(f.last() == head + tail);
    f.logger.error(ex, {"k", 1}, "value {}", throws_when_formatted{});
    std::string with_field = head;
    with_field += R"("k":1,)";
    with_field += tail;
    CHECK(f.last() == with_field);
    CHECK(errors == 0);
}

TEST_CASE("exceptions: a message that fails to format is replaced by a placeholder", "[exceptions]")
{
    const fixture f;
    int errors = 0;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string & /*msg*/) { ++errors; });
    const std::string head = R"({"logger":"t","level":"info","k":1,"message":"<jspdlog: message format threw)";

    SECTION("a long what() is cut on a UTF-8 boundary")
    {
        f.logger.info({"k", 1}, "{}", test_support::throws_long_when_formatted{});
        CHECK(f.last() == head + ": " + std::string(255, 'a') + R"(>"})");
    }
    SECTION("something else than a std::exception")
    {
        f.logger.info({"k", 1}, "{}", test_support::throws_int_when_formatted{});
        CHECK(f.last() == head + R"(>"})");
    }
#if JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT && !JSPDLOG_DETAIL_STD_FORMAT
    SECTION("a malformed runtime format string")
    {
        f.logger.info({"k", 1}, spdlog::fmt_lib::runtime("{"), 1);
        CHECK(f.last().find(head + ": ") == 0);
    }
#endif
    CHECK(f.sink->lines.size() == 1);
    CHECK(errors == 0);
}

TEST_CASE("exceptions: memory that runs out while formatting a message goes to the error handler", "[exceptions]")
{
    const fixture f;
    int errors = 0;
    f.logger.spdlog_logger()->set_error_handler([&errors](const std::string & /*msg*/) { ++errors; });

    f.logger.info({"k", 1}, "{}", test_support::bad_alloc_when_formatted{});
    CHECK(f.sink->lines.empty());
    CHECK(errors == 1);
}

namespace
{

// The pointer to an exception that a handler would get from std::current_exception.
template <typename Throw>
std::exception_ptr caught(const Throw &raise)
{
    try
    {
        raise();
    }
    catch (...)
    {
        return std::current_exception();
    }
    return {};
}

// Logs the pointer with each exception call form, also through log(), and checks the lines.
void check_pointer_forms(const std::exception_ptr &p, const std::string &error)
{
    const fixture f;
    const std::string start = R"({"logger":"t","level":"error",)";
    const std::string head = start + error;
    const std::string with_field = start + R"("k":1,)" + error;

    f.logger.error(p);
    CHECK(f.last() == head + "}");
    f.logger.error(p, {"k", 1});
    CHECK(f.last() == with_field + "}");
    f.logger.error(p, "failed");
    CHECK(f.last() == head + R"(,"message":"failed"})");
    f.logger.error(p, "failed {}", 2);
    CHECK(f.last() == head + R"(,"message":"failed 2"})");
    f.logger.error(p, {"k", 1}, "failed {}", 3);
    CHECK(f.last() == with_field + R"(,"message":"failed 3"})");
    f.logger.log(jspdlog::level::err, p, {"k", 1}, "failed");
    CHECK(f.last() == with_field + R"(,"message":"failed"})");
    CHECK(f.sink->lines.size() == 6);
}

} // namespace

TEST_CASE("exceptions: the call forms take a std::exception_ptr", "[exceptions]")
{
    SECTION("a std::exception")
    {
        check_pointer_forms(
            std::make_exception_ptr(std::runtime_error("boom")), error_object("std::runtime_error", "boom")
        );
    }
    SECTION("a nested exception")
    {
        const std::exception_ptr p = caught([] {
            try
            {
                throw std::runtime_error("inner");
            }
            catch (...)
            {
                std::throw_with_nested(std::logic_error("outer"));
            }
        });
        check_pointer_forms(
            p,
            R"("error":{"type":"std::logic_error","message":"outer",)"
            R"("cause":{"type":"std::runtime_error","message":"inner"}})"
        );
    }
    SECTION("something that is not a std::exception")
    {
        check_pointer_forms(std::make_exception_ptr(42), R"("error":{"type":"unknown"})");
    }
    SECTION("a null pointer")
    {
        check_pointer_forms(std::exception_ptr{}, R"("error":null)");
    }
}

TEST_CASE("exceptions: std::current_exception() in catch (...)", "[exceptions]")
{
    const fixture f;
    try
    {
        throw 42; // NOLINT(bugprone-std-exception-baseclass): an exception that is not a std::exception
    }
    catch (...)
    {
        f.logger.error(std::current_exception(), {"job", 7}, "job failed");
    }
    CHECK(f.last() == R"({"logger":"t","level":"error","job":7,"error":{"type":"unknown"},"message":"job failed"})");
}

TEST_CASE("exceptions: a std::exception_ptr takes the error key as an exception does", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.key = "failure";
    opts.exception.type = "kind";
    opts.exception.message = "text";
    const fixture f("t", opts);
    f.logger.with({"a", 1}).error(std::make_exception_ptr(std::runtime_error("boom")), {"b", 2});
    CHECK(
        f.last() == R"({"logger":"t","level":"error","a":1,"b":2,)"
                    R"("failure":{"kind":"std::runtime_error","text":"boom"}})"
    );
    // A pointer that holds nothing still takes the key.
    f.logger.with({"a", 1}).error(std::exception_ptr{});
    CHECK(f.last() == R"({"logger":"t","level":"error","a":1,"failure":null})");
}

TEST_CASE("exceptions: a disabled level does not look at a std::exception_ptr", "[exceptions]")
{
    fixture f;
    f.logger.set_level(jspdlog::level::off);
    const std::exception_ptr p = std::make_exception_ptr(jspdlog_test::counting_error("boom"));
    jspdlog_test::what_calls = 0;
    f.logger.error(p);
    f.logger.error(p, {"k", 1});
    f.logger.error(p, "failed");
    f.logger.error(p, {"k", 1}, "failed {}", 1);
    CHECK(jspdlog_test::what_calls == 0);
    CHECK(f.sink->lines.empty());

    f.logger.set_level(jspdlog::level::trace);
    f.logger.error(p);
    CHECK(jspdlog_test::what_calls == 1);
}

TEST_CASE("exceptions: an exception message is escaped", "[exceptions]")
{
    const fixture f;
    f.logger.error(std::runtime_error("a \"quoted\"\nline"));
    const std::string expected = std::string(R"({"logger":"t","level":"error",)") +
                                 R"("error":{"type":"std::runtime_error","message":"a \"quoted\"\nline"}})";
    CHECK(f.last() == expected);
}

namespace
{

// A category of your own, whose messages do not depend on the system.
class test_category final : public std::error_category
{
public:
    [[nodiscard]] const char *name() const noexcept override { return "test"; }
    [[nodiscard]] std::string message(int code) const override { return "failure " + std::to_string(code); }
};

// A category without a name, which the standard allows to return a null pointer.
class nameless_category final : public std::error_category
{
public:
    [[nodiscard]] const char *name() const noexcept override { return nullptr; }
    [[nodiscard]] std::string message(int code) const override { return "nameless " + std::to_string(code); }
};

std::error_code test_error(int code)
{
    static const test_category CATEGORY;
    return {code, CATEGORY};
}

std::string error_object(const std::string &message, int code, const std::string &category)
{
    return R"({"type":"std::error_code","message":")" + message + R"(","code":)" + std::to_string(code) +
           R"(,"category":")" + category + R"("})";
}

} // namespace

TEST_CASE("exceptions: a std::error_code is an exception argument and a value", "[exceptions]")
{
    const fixture f;
    const std::error_code ec = test_error(104);
    const std::string object = error_object("failure 104", 104, "test");

    f.logger.error(ec, {"peer", "10.0.0.7"}, "accepting a client failed");
    CHECK(
        f.last() == R"({"logger":"t","level":"error","peer":"10.0.0.7","error":)" + object +
                        R"(,"message":"accepting a client failed"})"
    );

    // Every call form gives the line of the value form, as it does for an exception.
    const fields named{"k", 1};
    const std::string text = "a 7";
    f.logger.error({"error", ec});
    const std::string none = f.last();
    f.logger.error(ec);
    CHECK(f.last() == none);
    CHECK(none == R"({"logger":"t","level":"error","error":)" + object + "}");

    f.logger.error({"error", ec}, "a 7");
    const std::string with_message = f.last();
    f.logger.error(ec, "a {}", 7);
    CHECK(f.last() == with_message);
    f.logger.error(ec, text);
    CHECK(f.last() == with_message);

    f.logger.error({"k", 1, "error", ec});
    const std::string with_fields = f.last();
    f.logger.error(ec, {"k", 1});
    CHECK(f.last() == with_fields);
    f.logger.error(ec, named);
    CHECK(f.last() == with_fields);

    f.logger.error({"k", 1, "error", ec}, "a 7");
    const std::string with_both = f.last();
    f.logger.error(ec, {"k", 1}, "a {}", 7);
    CHECK(f.last() == with_both);
    f.logger.error(ec, named, text);
    CHECK(f.last() == with_both);

    // Every level, and log().
    const auto same = [&](const auto &via_call, jspdlog::level lvl) {
        via_call();
        const std::string a = f.last();
        f.logger.log(lvl, ec, {"k", 1}, "a 7");
        CHECK(a == f.last());
    };
    same([&] { f.logger.trace(ec, {"k", 1}, "a 7"); }, jspdlog::level::trace);
    same([&] { f.logger.debug(ec, {"k", 1}, "a 7"); }, jspdlog::level::debug);
    same([&] { f.logger.info(ec, {"k", 1}, "a 7"); }, jspdlog::level::info);
    same([&] { f.logger.warn(ec, {"k", 1}, "a 7"); }, jspdlog::level::warn);
    same([&] { f.logger.critical(ec, {"k", 1}, "a 7"); }, jspdlog::level::critical);

    // The same through a child logger and at the call site.
    f.logger.with({"a", 1}).error(ec);
    CHECK(f.last() == R"({"logger":"t","level":"error","a":1,"error":)" + object + "}");
    f.logger.at(jspdlog::call_site{}).error(ec, "x");
    CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + object + R"(,"message":"x"})");
}

TEST_CASE("exceptions: a std::error_code as a field value has fixed keys", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.code = "num";
    opts.exception.category = "domain";
    const fixture f("t", opts);
    const std::error_code ec = test_error(5);
    f.logger.info({"e", ec});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":)" + error_object("failure 5", 5, "test") + "}");
    f.logger.info({"e", std::vector<std::error_code>{ec, test_error(-1)}});
    CHECK(
        f.last() == R"({"logger":"t","level":"info","e":[)" + error_object("failure 5", 5, "test") + "," +
                        error_object("failure -1", -1, "test") + "]}"
    );
    // The call form uses the keys of the options.
    f.logger.error(ec);
    CHECK(
        f.last() == R"({"logger":"t","level":"error","error":{"type":"std::error_code","message":"failure 5",)"
                    R"("num":5,"domain":"test"}})"
    );
}

TEST_CASE("exceptions: the code of an error code is written as it is", "[exceptions]")
{
    const fixture f;
    for (const int code : {0, 1, -1, 104, std::numeric_limits<int>::max(), std::numeric_limits<int>::min()})
    {
        INFO(code);
        f.logger.error(test_error(code));
        CHECK(
            f.last() == R"({"logger":"t","level":"error","error":)" +
                            error_object("failure " + std::to_string(code), code, "test") + "}"
        );
    }

    // A category without a name gives an empty string.
    static const nameless_category NAMELESS;
    f.logger.error(std::error_code(3, NAMELESS));
    CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + error_object("nameless 3", 3, "") + "}");

    // A default error code is the zero of the system category.
    const std::error_code none;
    f.logger.error(none);
    CHECK(
        f.last() ==
        R"({"logger":"t","level":"error","error":)" + error_object(none.message(), 0, none.category().name()) + "}"
    );

    // The standard errors of the generic category have a message of the system.
    const std::error_code generic = std::make_error_code(std::errc::connection_reset);
    f.logger.error(generic);
    CHECK(
        f.last() ==
        R"({"logger":"t","level":"error","error":)" + error_object(generic.message(), generic.value(), "generic") + "}"
    );
}

#if JSPDLOG_DETAIL_HAS_RTTI
TEST_CASE("exceptions: a std::system_error has a code and a category, alone and as a cause", "[exceptions]")
{
    const fixture f;
    const std::system_error ex(test_error(7), "context");
    const std::string what = ex.what();
    const std::string object = R"({"type":"std::system_error","message":")" + what + R"(","code":7,"category":"test"})";

    f.logger.error(ex);
    CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + object + "}");
    f.logger.info({"e", ex});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":)" + object + "}");
    f.logger.error(std::make_exception_ptr(ex));
    CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + object + "}");

    // As a cause, and as the outer exception of a plain one.
    std::exception_ptr nested;
    try
    {
        try
        {
            throw std::system_error(ex);
        }
        catch (...)
        {
            std::throw_with_nested(std::runtime_error("outer"));
        }
    }
    catch (...)
    {
        nested = std::current_exception();
    }
    const std::string chain = R"({"type":"std::runtime_error","message":"outer","cause":)" + object + "}";
    f.logger.error(nested);
    CHECK(f.last() == R"({"logger":"t","level":"error","error":)" + chain + "}");
    f.logger.info({"e", nested});
    CHECK(f.last() == R"({"logger":"t","level":"info","e":)" + chain + "}");

    // An exception that is not a std::system_error has none.
    f.logger.error(std::runtime_error("plain"));
    CHECK(f.last() == R"({"logger":"t","level":"error","error":{"type":"std::runtime_error","message":"plain"}})");
}

TEST_CASE("exceptions: the classes derived from std::system_error have a code too", "[exceptions]")
{
    const fixture f;
    const std::filesystem::filesystem_error fs("cannot open", test_error(2));
    f.logger.error(fs);
    CHECK(f.last().find(R"("code":2,"category":"test"}})") != std::string::npos);
    // The standard libraries spell the type with their own inline namespaces, such as std::__fs::filesystem.
    CHECK(f.last().find("filesystem_error") != std::string::npos);

    // Only where the standard library derives it from std::system_error, which the old string ABI of libstdc++ does
    // not.
    if constexpr (std::is_base_of_v<std::system_error, std::ios_base::failure>)
    {
        const std::ios_base::failure io("io failed", test_error(9));
        f.logger.error(io);
        CHECK(f.last().find(R"("code":9,"category":"test"}})") != std::string::npos);
    }
}
#endif

TEST_CASE("exceptions: the options name the code and the category", "[exceptions]")
{
    auto opts = test_support::deterministic_options();
    opts.exception.code = "number";
    opts.exception.category = "domain";
    const fixture f("t", opts);
    f.logger.error(test_error(4), {"k", 1});
    CHECK(
        f.last() == R"({"logger":"t","level":"error","k":1,"error":{"type":"std::error_code","message":"failure 4",)"
                    R"("number":4,"domain":"test"}})"
    );
}

TEST_CASE("exceptions: a std::error_code under every preset", "[exceptions]")
{
    for (auto options : {
             jspdlog::json_options{},
             jspdlog::presets::ecs(),
             jspdlog::presets::gcp(),
             jspdlog::presets::datadog(),
             jspdlog::presets::otel(),
         })
    {
        options.timestamp.key = std::nullopt;
        options.logger_key = std::nullopt;
        options.process_key = std::nullopt;
        options.thread_key = std::nullopt;
        options.level_key = std::nullopt;
        options.severity_key = std::nullopt;
        const fixture f("t", options);
        const auto &e = options.exception;
        const std::string expected = R"({")" + e.key + R"(":{")" + e.type + R"(":"std::error_code",")" + e.message +
                                     R"(":"failure 8",")" + e.code + R"(":8,")" + e.category + R"(":"test"}})";
        f.logger.error(test_error(8));
        CHECK(f.last() == expected);
    }
}
