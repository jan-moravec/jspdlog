// Covers jspdlog/glaze.h, which makes the types that glaze writes as objects field values.

#include <jspdlog/glaze.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <glaze/glaze.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace glaze_test
{
// Reflected by glaze, as an aggregate.
struct limits
{
    int soft = 10;
    int hard = 100;
    std::vector<std::string> names{"a", "b"};
    std::optional<int> unset;
};

// Written by glaze through its glz::meta, with the member renamed.
struct renamed
{
    int value = 7;
};

// An aggregate glaze could reflect, but with a jspdlog_serialize function, which wins.
struct own_form
{
    int value = 1;
};

inline void jspdlog_serialize(jspdlog::json_writer &w, const own_form &v)
{
    w.value(v.value * 2);
}

// A string that is not valid UTF-8.
struct text
{
    std::string value;
};
} // namespace glaze_test

template <>
struct glz::meta<glaze_test::renamed>
{
    using T = glaze_test::renamed;
    static constexpr auto value = object("renamed_value", &T::value);
};

TEST_CASE("glaze: reflected aggregates and glz::meta types are written as glaze writes them", "[glaze]")
{
    const test_support::fixture f;
    f.logger.info({"limits", glaze_test::limits{}, "renamed", glaze_test::renamed{}}, "ok");
    CHECK(
        f.last() == R"({"logger":"t","level":"info","limits":{"soft":10,"hard":100,"names":["a","b"]},)"
                    R"("renamed":{"renamed_value":7},"message":"ok"})"
    );
}

TEST_CASE("glaze: glz::generic is written as JSON", "[glaze]")
{
    glz::generic g;
    g["list"] = std::vector<int>{1, 2};
    g["name"] = "x";
    const jspdlog::fields f{"g", g};
    CHECK(f.to_json() == R"({"g":{"list":[1,2],"name":"x"}})");
}

TEST_CASE("glaze: types jspdlog writes keep jspdlog's form", "[glaze]")
{
    const std::vector<glaze_test::limits> list(1);
    const std::map<std::string, glaze_test::renamed> map = {{"r", {}}};
    const std::optional<glaze_test::renamed> empty;
    const jspdlog::fields f{"own", glaze_test::own_form{}, "list", list, "map", map, "empty", empty};
    CHECK(
        f.to_json() == R"({"own":2,"list":[{"soft":10,"hard":100,"names":["a","b"]}],)"
                       R"("map":{"r":{"renamed_value":7}},"empty":null})"
    );
}

TEST_CASE("glaze: invalid UTF-8 in the text glaze writes is replaced", "[glaze]")
{
    const std::string u = "\xEF\xBF\xBD";
    const jspdlog::fields f{
        "t",
        glaze_test::text{"\xC3\xA9 a\xFF"
                         "b\xE2\x82"},
        "valid",
        glaze_test::text{"\xC3\xA9"}
    };
    CHECK(f.to_json() == "{\"t\":{\"value\":\"\xC3\xA9 a" + u + "b" + u + "\"},\"valid\":{\"value\":\"\xC3\xA9\"}}");
}
