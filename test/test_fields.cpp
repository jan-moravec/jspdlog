#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using jspdlog::fields;
using jspdlog::raw_json;

TEST_CASE("fields: scalar types", "[fields]")
{
    CHECK(fields{"v", nullptr}.to_json() == R"({"v":null})");
    CHECK(fields{"v", "text"}.to_json() == R"({"v":"text"})");
    CHECK(fields{"v", std::string{"text"}}.to_json() == R"({"v":"text"})");
    CHECK(fields{"v", std::string_view{"text"}}.to_json() == R"({"v":"text"})");
    CHECK(fields{"v", static_cast<const char *>(nullptr)}.to_json() == R"({"v":null})");
    CHECK(fields{"v", true}.to_json() == R"({"v":true})");
    CHECK(fields{"v", false}.to_json() == R"({"v":false})");
    CHECK(fields{"v", 'a'}.to_json() == R"({"v":"a"})");
    CHECK(fields{"v", static_cast<signed char>(-5)}.to_json() == R"({"v":-5})");
    CHECK(fields{"v", static_cast<std::uint8_t>(200)}.to_json() == R"({"v":200})");
    CHECK(fields{"v", short{-3}}.to_json() == R"({"v":-3})");
    CHECK(fields{"v", std::numeric_limits<std::int64_t>::min()}.to_json() == R"({"v":-9223372036854775808})");
    CHECK(fields{"v", std::numeric_limits<std::uint64_t>::max()}.to_json() == R"({"v":18446744073709551615})");
}

TEST_CASE("fields: string-like user types are strings", "[fields]")
{
    struct view_like
    {
        // Implicit on purpose: the conversion to std::string_view is what makes it a string.
        // NOLINTNEXTLINE(*-explicit-constructor,hicpp-explicit-conversions)
        operator std::string_view() const { return "like"; }
    };
    CHECK(fields{"v", view_like{}}.to_json() == R"({"v":"like"})");
    fields f;
    f.insert("k", view_like{});
    CHECK(f.to_json() == R"({"k":"like"})");
}

// Types without a JSON form (wide characters, pointers, unknown classes) are rejected at compile time: see
// test/compile_fail/value_*.cpp.

TEST_CASE("fields: floating point", "[fields]")
{
    CHECK(fields{"v", 1.5}.to_json() == R"({"v":1.5})");
    CHECK(fields{"v", 2.0}.to_json() == R"({"v":2.0})");
    CHECK(fields{"v", 1.5f}.to_json() == R"({"v":1.5})");
    CHECK(fields{"v", 3.0L}.to_json() == R"({"v":3.0})");
    CHECK(fields{"v", -0.0}.to_json() == R"({"v":-0.0})");
    CHECK(fields{"v", 1e300}.to_json() == R"({"v":1e+300})");
    CHECK(fields{"v", std::numeric_limits<double>::quiet_NaN()}.to_json() == R"({"v":null})");
    CHECK(fields{"v", std::numeric_limits<double>::infinity()}.to_json() == R"({"v":null})");
}

TEST_CASE("fields: raw_json and nesting", "[fields]")
{
    CHECK(fields{"v", raw_json{"[1,2]"}}.to_json() == R"({"v":[1,2]})");
    CHECK(fields{"v", raw_json{""}}.to_json() == R"({"v":null})");
    CHECK(fields{"v", raw_json{" "}}.to_json() == R"({"v":null})");
    CHECK(fields{"v", raw_json{"\n"}}.to_json() == R"({"v":null})");
    CHECK(fields{"v", raw_json{"\r\n\t "}}.to_json() == R"({"v":null})");
    CHECK(fields{"v", fields{"a", 1, "b", "x"}}.to_json() == R"({"v":{"a":1,"b":"x"}})");
    CHECK(fields{"v", fields{}}.to_json() == R"({"v":{}})");
    CHECK(fields{"v", fields{"w", fields{"x", 1}}}.to_json() == R"({"v":{"w":{"x":1}}})");
}

TEST_CASE("fields: strings are escaped", "[fields]")
{
    const std::string expected = R"({"key":"va\\l\n\"q\""})"; // outside CHECK(): MSVC raw-literal quirk
    CHECK(fields{"key", "va\\l\n\"q\""}.to_json() == expected);
    CHECK(fields{std::string_view{"sv"}, 1}.to_json() == R"({"sv":1})");
}

TEST_CASE("fields: a key that would not be written as it is given is rejected at once", "[fields]")
{
    // A quote, a backslash, control characters, and invalid UTF-8: a lone byte, a truncated sequence, an overlong form
    // and a surrogate.
    const std::vector<std::string> keys = {
        "k\"ey",
        "a\\b",
        "new\nline",
        std::string(1, '\0'),
        "\x1F",
        "a\xFF",
        "a\xC3",
        "\xC0\xAF",
        "\xED\xA0\x80",
    };
    const test_support::fixture logged;
    for (const std::string &key : keys)
    {
        INFO(key);
        // insert leaves the fields as they were.
        fields f{"a", 1};
        CHECK_THROWS_AS(f.insert(key, 2), std::invalid_argument);
        CHECK(f.to_json() == R"({"a":1})");
        CHECK_FALSE(f.contains(key));
        CHECK_THROWS_AS((fields{"a", 1, key, 2}), std::invalid_argument);
        // with and static_fields take a fields object.
        CHECK_THROWS_AS(logged.logger.with({key, 1}), std::invalid_argument);
        jspdlog::json_options options;
        CHECK_THROWS_AS((options.static_fields = {key, 1}), std::invalid_argument);
        CHECK(options.static_fields.empty());
    }
    SECTION("the message shows the key escaped")
    {
        try
        {
            const fields f{"k\"\n\xFF", 1};
            FAIL("no exception");
        }
        catch (const std::invalid_argument &ex)
        {
            const std::string expected = R"(jspdlog: field key "k\"\n)"
                                         "\xEF\xBF\xBD"
                                         R"(" is not written as it is given)";
            CHECK(std::string(ex.what()).rfind(expected, 0) == 0);
        }
    }
    SECTION("a valid key outside ASCII is plain")
    {
        CHECK(fields{"gr\xC3\xB6\xC3\x9F", 1}.to_json() == "{\"gr\xC3\xB6\xC3\x9F\":1}");
    }
}

TEST_CASE("fields: a char array key ends at its first null character or at its end", "[fields]")
{
    // Buffers filled at run time, which need not hold a null character. AddressSanitizer reports a read past them.
    // NOLINTBEGIN(misc-const-correctness)
    char unterminated[4] = {'a', 'b', 'c', 'd'};
    char early[8] = {'a', 'b', '\0', 'c', 'd', 'e', 'f', 'g'};
    char padded[8] = {'a', 'b'};
    char escaped[3] = {'a', '"', 'b'};
    // NOLINTEND(misc-const-correctness)

    SECTION("in a braced list")
    {
        const test_support::fixture f;
        f.logger.info({unterminated, 1, early, 2});
        CHECK(f.last() == R"({"logger":"t","level":"info","abcd":1,"ab":2})");
        f.logger.info({padded, 1, escaped, 2});
        const std::string expected = R"({"logger":"t","level":"info","ab":1,"a\"b":2})"; // MSVC quirk
        CHECK(f.last() == expected);
    }
    SECTION("in a fields object")
    {
        CHECK(fields{unterminated, 1}.to_json() == R"({"abcd":1})");
        CHECK(fields{early, 1}.to_json() == R"({"ab":1})");
        CHECK(fields{padded, 1, "n", 2}.to_json() == R"({"ab":1,"n":2})");
        CHECK_THROWS_AS((fields{escaped, 1}), std::invalid_argument);
        const fields two{"k", 0, unterminated, 1};
        CHECK(two.contains("abcd"));
        CHECK(two.to_json() == R"({"k":0,"abcd":1})");
    }
    SECTION("in insert and contains")
    {
        fields f;
        f.insert(unterminated, 1);
        f.insert(early, 2);
        f.insert(padded, 3);
        CHECK(f.contains(unterminated));
        CHECK(f.contains(early));
        CHECK(f.to_json() == R"({"abcd":1,"ab":3})");
    }
    SECTION("in a serializer")
    {
        spdlog::memory_buf_t buffer;
        jspdlog::json_writer w(buffer);
        w.begin_object();
        w.key(unterminated);
        w.value(1);
        w.member(early, 2);
        w.end_object();
        const std::string out(buffer.data(), buffer.size());
        CHECK(out == R"({"abcd":1,"ab":2})");
    }
    SECTION("a literal is its text")
    {
        const char literal[] = "key";
        CHECK(fields{literal, 1}.to_json() == R"({"key":1})");
    }
}

TEST_CASE("fields: text beyond the 4 GiB of the payload protocol is rejected", "[fields]")
{
    // Checked on the size alone: building fields that large would need more memory than a test should use.
    CHECK_NOTHROW(jspdlog::detail::check_fields_size(jspdlog::detail::MAX_FIELDS_SIZE));
#if SIZE_MAX > 0xffffffff
    CHECK_THROWS_AS(jspdlog::detail::check_fields_size(jspdlog::detail::MAX_FIELDS_SIZE + 1), std::length_error);
#endif
}

TEST_CASE("fields: ordering, replacement and merge", "[fields]")
{
    SECTION("keys keep insertion order and later inserts replace earlier ones in place")
    {
        const fields p{"b", 1, "a", 2, "b", 3};
        CHECK(p.size() == 2);
        CHECK(p.to_json() == R"({"b":3,"a":2})");
        CHECK(p.contains("a"));
        CHECK_FALSE(p.contains("c"));
    }
    SECTION("merge and operator+ let the right-hand side win")
    {
        const fields lhs{"a", 1, "b", 1};
        const fields rhs{"b", 2, "c", 2};
        CHECK((lhs + rhs).to_json() == R"({"a":1,"b":2,"c":2})");
        CHECK((rhs + lhs).to_json() == R"({"b":1,"c":2,"a":1})");

        fields merged = lhs;
        merged.merge(rhs);
        CHECK(merged.to_json() == R"({"a":1,"b":2,"c":2})");
    }
    SECTION("self-merge is harmless")
    {
        fields p{"a", 1};
        p.merge(p);
        CHECK(p.to_json() == R"({"a":1})");
    }
    SECTION("empty / clear")
    {
        fields p;
        CHECK(p.empty());
        CHECK(p.to_json() == "{}");
        p.insert("a", 1);
        CHECK_FALSE(p.empty());
        p.clear();
        CHECK(p.empty());
    }
}

TEST_CASE("fields: replacing a value splices the text", "[fields]")
{
    SECTION("first, middle and last, with a longer and a shorter value")
    {
        fields p{"a", 1, "b", 22, "c", 333};
        p.insert("a", "much longer");
        CHECK(p.to_json() == R"({"a":"much longer","b":22,"c":333})");
        p.insert("b", 7);
        CHECK(p.to_json() == R"({"a":"much longer","b":7,"c":333})");
        p.insert("c", fields{"x", 1, "y", 2});
        CHECK(p.to_json() == R"({"a":"much longer","b":7,"c":{"x":1,"y":2}})");
        p.insert("a", 0);
        CHECK(p.to_json() == R"({"a":0,"b":7,"c":{"x":1,"y":2}})");
        CHECK(p.size() == 3);
    }
    SECTION("lookups still find every key after the text moved")
    {
        fields p{"a", 1, "b", 2, "c", 3};
        p.insert("a", std::string(100, 'x'));
        CHECK(p.contains("a"));
        CHECK(p.contains("b"));
        CHECK(p.contains("c"));
        p.insert("c", 4);
        p.insert("b", std::string(50, 'y'));
        CHECK(p.size() == 3);
        CHECK(p.to_json() == R"({"a":")" + std::string(100, 'x') + R"(","b":")" + std::string(50, 'y') + R"(","c":4})");
    }
}

TEST_CASE("fields: merge with overlaps", "[fields]")
{
    fields lhs{"a", 1, "k1", "left", "b", 2};
    const fields rhs{"k1", "right-and-longer", "c", 3, "a", 10, "k2", 4};
    lhs.merge(rhs);
    const std::string expected = R"({"a":10,"k1":"right-and-longer","b":2,"c":3,"k2":4})";
    CHECK(lhs.to_json() == expected);
    CHECK(lhs.size() == 5);
    CHECK(lhs.contains("k2"));

    SECTION("the right-hand side is unchanged and a copy is independent")
    {
        const fields copy = lhs;
        lhs.insert("a", "changed");
        CHECK(copy.to_json() == expected);
        CHECK(rhs.size() == 4);
    }
    SECTION("an empty side")
    {
        fields empty;
        empty.merge(rhs);
        CHECK(empty.to_json() == rhs.to_json());
        fields again = rhs;
        again.merge(fields{});
        CHECK(again.to_json() == rhs.to_json());
    }
}

TEST_CASE("fields: non-ASCII keys", "[fields]")
{
    fields p{
        "gr\xC3\xB6\xC3\x9F"
        "e",
        1,
        "\xE5\x90\x8D\xE5\x89\x8D",
        2,
        "plain",
        3
    };
    CHECK(p.size() == 3);
    CHECK(p.contains(
        "gr\xC3\xB6\xC3\x9F"
        "e"
    ));
    CHECK(p.contains("\xE5\x90\x8D\xE5\x89\x8D"));
    // Keys that differ only in a byte of 0x80 or more stay apart.
    CHECK_FALSE(p.contains("\xE5\x90\x8D\xE5\x89\x8E"));

    p.insert("\xE5\x90\x8D\xE5\x89\x8D", 20);
    p.insert(
        "gr\xC3\xB6\xC3\x9F"
        "e",
        "twice as long as before"
    );
    p.insert("plain", 30);
    const std::string expected = "{\"gr\xC3\xB6\xC3\x9F"
                                 "e\":\"twice as long as before\","
                                 "\"\xE5\x90\x8D\xE5\x89\x8D\":20,\"plain\":30}";
    CHECK(p.to_json() == expected);

    // A long key, past the inline part of spdlog's buffer.
    std::string longer;
    for (int i = 0; i < 500; ++i)
    {
        longer += "\xC3\xA9";
    }
    p.insert(longer, 5);
    p.insert(longer, 6);
    CHECK(p.size() == 4);
    CHECK(p.contains(longer));
}

TEST_CASE("fields: a braced list escapes keys that a fields object rejects", "[fields]")
{
    const test_support::fixture f;
    // Valid keys of 0x80 and more, a backslash form and the character it names.
    const std::string expected = "{\"logger\":\"t\",\"level\":\"info\",\"\xC3\xA9\":1,\"\xC3\xA8\":2,"
                                 "\"\\n\":3,\"\\\\n\":4}";
    f.logger.info({"\xC3\xA9", 1, "\xC3\xA8", 2, "\n", 3, "\\n", 4});
    CHECK(f.last() == expected);
    CHECK_THROWS_AS((fields{"\xC3\xA9", 1, "\xC3\xA8", 2, "\n", 3, "\\n", 4}), std::invalid_argument);
}

namespace
{
struct throws_halfway
{
};

// Writes part of an object, then fails.
void jspdlog_serialize(jspdlog::json_writer &w, const throws_halfway & /*unused*/)
{
    w.begin_object();
    w.member("x", 1);
    throw std::runtime_error("serializer failed");
}
} // namespace

TEST_CASE("fields: a serializer that throws leaves the set unchanged", "[fields]")
{
    fields p{"a", 1, "b", 2};
    CHECK_THROWS_AS(p.insert("c", throws_halfway{}), std::runtime_error);
    CHECK(p.to_json() == R"({"a":1,"b":2})");
    CHECK_FALSE(p.contains("c"));
    CHECK_THROWS_AS(p.insert("a", throws_halfway{}), std::runtime_error);
    CHECK(p.to_json() == R"({"a":1,"b":2})");
    p.insert("c", 3);
    CHECK(p.to_json() == R"({"a":1,"b":2,"c":3})");
}

TEST_CASE("fields: raw_json line breaks become spaces", "[fields]")
{
    const std::string json = fields{"v", raw_json{"{\n  \"a\": 1,\r\n  \"b\": [1, 2]\n}"}, "w", 1}.to_json();
    CHECK(json.find_first_of("\r\n") == std::string::npos);
    CHECK(json == "{\"v\":{   \"a\": 1,    \"b\": [1, 2] },\"w\":1}");
    CHECK(fields{"v", raw_json{"[1,2]"}}.to_json() == R"({"v":[1,2]})");
    // A serializer that calls raw is held to the same rule.
    spdlog::memory_buf_t buffer;
    jspdlog::json_writer w(buffer);
    w.begin_array();
    w.raw("[1,\n2]");
    w.raw("1\r\n");
    w.end_array();
    CHECK(std::string(buffer.data(), buffer.size()) == "[[1, 2],1  ]");
}
