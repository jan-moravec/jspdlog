// Covers jspdlog/glaze.h, which makes the types that glaze writes as objects field values.

#include <jspdlog/glaze.h>

#include "test_support.h"

#include <catch2/catch_test_macros.hpp>

#include <glaze/glaze.hpp>

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// MSVC cannot reflect the members of a type with internal linkage, so these types are in a named namespace.
// NOLINTBEGIN(misc-use-internal-linkage)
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

inline void jspdlog_serialize(jspdlog::json_writer &w, const own_form & /*unused*/)
{
    w.raw(R"("own form")");
}

// An enum that glaze writes by name through its glz::meta, and jspdlog through format_as.
enum class color
{
    red,
    green,
};

inline std::string_view format_as(color c)
{
    return c == color::red ? "RED" : "GREEN";
}

// A member of a type that glaze writes is written by glaze.
struct paint
{
    color shade = color::green;
};

// Reflected by glaze, and also callable without arguments, so jspdlog calls it when the line is written.
struct next_id
{
    int base = 41;
    int operator()() const { return base + 1; }
};

// A string that is not valid UTF-8.
struct text
{
    std::string value;
};
} // namespace glaze_test
// NOLINTEND(misc-use-internal-linkage)

using glaze_test::color;
using glaze_test::limits;
using glaze_test::next_id;
using glaze_test::own_form;
using glaze_test::paint;
using glaze_test::renamed;
using glaze_test::text;

template <>
struct glz::meta<renamed>
{
    // glaze looks up these names.
    using T = renamed;                                                // NOLINT(readability-identifier-naming)
    static constexpr auto value = object("renamed_value", &T::value); // NOLINT(readability-identifier-naming)
};

template <>
struct glz::meta<color>
{
    using enum color;
    static constexpr auto value = enumerate(red, green); // NOLINT(readability-identifier-naming)
};

TEST_CASE("glaze: reflected aggregates and glz::meta types are written as glaze writes them", "[glaze]")
{
    const test_support::fixture f;
    f.logger.info({"limits", limits{}, "renamed", renamed{}}, "ok");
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
    const std::vector<limits> list(1);
    const std::map<std::string, renamed> map = {{"r", {}}};
    const std::optional<renamed> empty;
    const jspdlog::fields f{
        "own", own_form{}, "list", list, "map", map, "empty", empty, "color", color::green, "paint", paint{}
    };
    // {fmt} 9, inside spdlog 1.12, has no format_as, so jspdlog writes the enum as its number there.
#if defined(FMT_VERSION) && FMT_VERSION >= 100000
    const std::string expected_color = R"("GREEN")";
#else
    const std::string expected_color = "1";
#endif
    CHECK(
        f.to_json() == R"({"own":"own form","list":[{"soft":10,"hard":100,"names":["a","b"]}],)"
                       R"("map":{"r":{"renamed_value":7}},"empty":null,"color":)" +
                           expected_color + R"(,"paint":{"shade":"green"}})"
    );
}

TEST_CASE("glaze: a reflected functor stays lazy", "[glaze]")
{
    const test_support::fixture f;
    f.logger.info({"id", next_id{}});
    CHECK(f.last() == R"({"logger":"t","level":"info","id":42})");
}

TEST_CASE("glaze: invalid UTF-8 in the text glaze writes is replaced", "[glaze]")
{
    const std::string u = "\xEF\xBF\xBD";
    text invalid;
    invalid.value = "\xC3\xA9 a\xFF"
                    "b\xE2\x82";
    text valid;
    valid.value = "\xC3\xA9";
    const jspdlog::fields f{"t", invalid, "valid", valid};
    std::string expected = "{\"t\":{\"value\":\"\xC3\xA9 a";
    expected.append(u).append("b").append(u).append("\"},\"valid\":{\"value\":\"\xC3\xA9\"}}");
    CHECK(f.to_json() == expected);
}

TEST_CASE("glaze: control characters in the text glaze writes are escaped", "[glaze]")
{
    text controls;
    controls.value = std::string(
        "a\x01"
        "b\x1f"
        "c\0d",
        7
    );
    const jspdlog::fields f{"t", controls};
    const std::string json = f.to_json();
    // Outside CHECK(): MSVC raw-literal quirk with backslashes.
    const std::string expected = R"({"t":{"value":"a\u0001b\u001Fc\u0000d"}})";
    CHECK(json == expected);
    for (const char c : json)
    {
        CHECK(static_cast<unsigned char>(c) >= 0x20U);
    }
}
