// Covers jspdlog/boost_json.h, which makes Boost.JSON values field values.

#include <jspdlog/boost_json.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <boost/json.hpp>

#include <cstdint>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

TEST_CASE("boost_json: objects, arrays and scalars are written as JSON", "[boost_json]")
{
    const test_support::fixture f;
    const boost::json::value object = boost::json::parse(R"({"zebra":true,"limit":10,"note":"a \"quote\"\n"})");
    const boost::json::value array = {1, -2, 2.5, "a", nullptr, boost::json::array{}, boost::json::object{}};
    const boost::json::value numbers = {
        std::numeric_limits<std::uint64_t>::max(),
        std::numeric_limits<std::int64_t>::min(),
        1.0,
        1e300,
    };

    f.logger.info({"object", object, "array", array, "numbers", numbers}, "ok");
    // A local, because MSVC mis-stringifies raw literals with backslashes inside assertion macros.
    const std::string expected =
        R"({"logger":"t","level":"info","object":{"zebra":true,"limit":10,"note":"a \"quote\"\n"},)"
        R"("array":[1,-2,2.5,"a",null,[],{}],)"
        R"("numbers":[18446744073709551615,-9223372036854775808,1.0,1e+300],"message":"ok"})";
    CHECK(f.last() == expected);
}

TEST_CASE("boost_json: an object, an array and a string on their own", "[boost_json]")
{
    const boost::json::object object = {{"b", 1}};
    const boost::json::array array = {1, "x"};
    const boost::json::string text("a\0b", 3);
    const jspdlog::fields f{"object", object, "array", array, "text", text};
    CHECK(f.to_json() == R"({"object":{"b":1},"array":[1,"x"],"text":"a\u0000b"})");
}

TEST_CASE("boost_json: values work in bound fields and containers", "[boost_json]")
{
    const test_support::fixture f;
    const boost::json::value one = {{"id", 1}};
    const std::vector<boost::json::value> list = {one, boost::json::value{{"id", 2}}};
    const std::map<std::string, boost::json::value> map = {{"first", one}};

    const auto child = f.logger.with({"stored", one});
    child.info({"list", list, "map", map});
    CHECK(
        f.last() == R"({"logger":"t","level":"info","stored":{"id":1},"list":[{"id":1},{"id":2}],)"
                    R"("map":{"first":{"id":1}}})"
    );
}

TEST_CASE("boost_json: invalid UTF-8 is replaced, and NaN and infinity are null", "[boost_json]")
{
    const std::string bad = "a\xFF"
                            "b";
    const std::string u = "\xEF\xBF\xBD";
    boost::json::object object;
    object[bad] = bad;
    object["nan"] = std::numeric_limits<double>::quiet_NaN();
    object["inf"] = std::numeric_limits<double>::infinity();
    const jspdlog::fields f{"o", object};
    std::string expected = R"({"o":{"a)";
    expected.append(u).append(R"(b":"a)").append(u).append(R"(b","nan":null,"inf":null}})");
    CHECK(f.to_json() == expected);
}

TEST_CASE("boost_json: a deeply nested value fails instead of overflowing the stack", "[boost_json]")
{
    // The destructor of a Boost.JSON value recurses, except for a resource whose deallocation does nothing.
    boost::json::monotonic_resource resource;
    boost::json::value deep = boost::json::array(&resource);
    for (int i = 0; i < 100000; ++i)
    {
        boost::json::array outer(&resource);
        outer.push_back(std::move(deep));
        deep = std::move(outer);
    }
    jspdlog::fields f;
    CHECK_THROWS_AS(f.insert("v", deep), std::length_error);
}
