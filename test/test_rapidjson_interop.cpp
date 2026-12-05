// Covers jspdlog/rapidjson.h, which makes RapidJSON values field values.

#include <jspdlog/rapidjson.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <rapidjson/document.h>

#include <limits>
#include <map>
#include <stdexcept>
#include <string>

namespace
{
rapidjson::Document parse(const char *text)
{
    rapidjson::Document d;
    d.Parse(text);
    REQUIRE_FALSE(d.HasParseError());
    return d;
}
} // namespace

TEST_CASE("rapidjson: objects, arrays and scalars are written as JSON", "[rapidjson]")
{
    const test_support::fixture f;
    const auto object = parse(R"({"zebra":true,"limit":10,"note":"a \"quote\"\n"})");
    const auto array = parse(R"([1,-2,2.5,"a",null,false,[],{}])");
    const auto numbers = parse(R"([18446744073709551615,-9223372036854775808,1e300])");

    f.logger.info({"object", object, "array", array, "numbers", numbers}, "ok");
    // A local, because MSVC mis-stringifies raw literals with backslashes inside assertion macros.
    const std::string expected =
        R"({"logger":"t","level":"info","object":{"zebra":true,"limit":10,"note":"a \"quote\"\n"},)"
        R"("array":[1,-2,2.5,"a",null,false,[],{}],)"
        R"("numbers":[18446744073709551615,-9223372036854775808,1e+300],"message":"ok"})";
    CHECK(f.last() == expected);
}

TEST_CASE("rapidjson: a value, a document and views of an object and an array", "[rapidjson]")
{
    const auto d = parse(R"({"a":{"b":[1,2]}})");
    const rapidjson::Value &a = d["a"];
    const jspdlog::fields f{"doc", d, "value", a, "object", a.GetObject(), "array", a["b"].GetArray()};
    CHECK(f.to_json() == R"({"doc":{"a":{"b":[1,2]}},"value":{"b":[1,2]},"object":{"b":[1,2]},"array":[1,2]})");

    // The views of a value that is not const are other types.
    auto mutable_doc = parse(R"({"b":[1,2]})");
    const jspdlog::fields m{"object", mutable_doc.GetObject(), "array", mutable_doc["b"].GetArray()};
    CHECK(m.to_json() == R"({"object":{"b":[1,2]},"array":[1,2]})");
}

TEST_CASE("rapidjson: values work in bound fields and containers", "[rapidjson]")
{
    const test_support::fixture f;
    const auto d = parse(R"([{"id":1},{"id":2}])");
    rapidjson::Document::AllocatorType allocator;
    std::map<std::string, rapidjson::Value> map;
    map.emplace("first", rapidjson::Value(d[0], allocator));

    const auto child = f.logger.with({"stored", d});
    child.info({"map", map});
    CHECK(f.last() == R"({"logger":"t","level":"info","stored":[{"id":1},{"id":2}],"map":{"first":{"id":1}}})");
}

TEST_CASE("rapidjson: duplicate member names and null characters are kept", "[rapidjson]")
{
    rapidjson::Document d;
    d.SetObject();
    auto &allocator = d.GetAllocator();
    const std::string with_null("a\0b", 3);
    d.AddMember("k", 1, allocator);
    d.AddMember("k", 2, allocator);
    d.AddMember(
        rapidjson::Value(with_null.data(), static_cast<rapidjson::SizeType>(with_null.size()), allocator),
        rapidjson::Value(with_null.data(), static_cast<rapidjson::SizeType>(with_null.size()), allocator),
        allocator
    );
    const jspdlog::fields f{"d", d};
    const std::string expected = R"({"d":{"k":1,"k":2,"a\u0000b":"a\u0000b"}})";
    CHECK(f.to_json() == expected);
}

TEST_CASE("rapidjson: invalid UTF-8 in a string is replaced", "[rapidjson]")
{
    const std::string bad = "a\xFF"
                            "b";
    const std::string u = "\xEF\xBF\xBD";
    rapidjson::Document d;
    d.SetObject();
    auto &allocator = d.GetAllocator();
    d.AddMember(rapidjson::Value(bad.c_str(), allocator), rapidjson::Value(bad.c_str(), allocator), allocator);
    const jspdlog::fields f{"d", d};
    std::string expected = R"({"d":{"a)";
    expected.append(u).append(R"(b":"a)").append(u).append(R"(b"}})");
    CHECK(f.to_json() == expected);
}

TEST_CASE("rapidjson: NaN and infinity are null", "[rapidjson]")
{
    rapidjson::Document d;
    d.SetArray();
    auto &allocator = d.GetAllocator();
    d.PushBack(std::numeric_limits<double>::quiet_NaN(), allocator);
    d.PushBack(std::numeric_limits<double>::infinity(), allocator);
    const jspdlog::fields f{"d", d};
    CHECK(f.to_json() == R"({"d":[null,null]})");
}

TEST_CASE("rapidjson: a deeply nested value fails instead of overflowing the stack", "[rapidjson]")
{
    rapidjson::Document::AllocatorType allocator;
    rapidjson::Value deep(rapidjson::kArrayType);
    for (int i = 0; i < 100000; ++i)
    {
        rapidjson::Value outer(rapidjson::kArrayType);
        outer.PushBack(deep, allocator);
        deep = outer;
    }
    jspdlog::fields f;
    CHECK_THROWS_AS(f.insert("v", deep), std::length_error);
}
