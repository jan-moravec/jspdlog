/**
 * @file
 * @brief Makes RapidJSON values and documents with UTF-8 encoding field values.
 *
 * Include it to log a rapidjson::Value, a rapidjson::Document or any other rapidjson::GenericValue with the UTF-8
 * encoding as it is, in a braced list, a fields object, a container or your own serializer. A rapidjson::GenericObject,
 * which GetObject returns, is written as an object too, and a rapidjson::GenericArray, which GetArray returns, as an
 * array. The header walks the value and writes each part through json_writer, so strings are escaped as jspdlog escapes
 * its own, invalid UTF-8 is replaced by U+FFFD, members keep their order and duplicate member names are kept.
 *
 * Integers are written as integers, a number that fits neither std::int64_t nor std::uint64_t as a floating-point
 * number, and NaN and infinity as null. Values with another encoding, such as rapidjson::UTF16, have no JSON form, and
 * the logging call does not compile.
 *
 * Include this header in every translation unit that logs such values. Without it, jspdlog has no JSON form for them,
 * and the logging call does not compile.
 *
 * @code
 * #include <jspdlog/rapidjson.h>
 *
 * rapidjson::Document config;
 * config.Parse(R"({"limits":[10,100]})");
 * logger.info({"config", config}, "loaded");
 * // {...,"config":{"limits":[10,100]},"message":"loaded"}
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <rapidjson/document.h>

#include <string_view>
#include <type_traits>

namespace jspdlog::detail
{
/**
 * @brief Whether T is, or derives from, a rapidjson::GenericValue with UTF-8 encoding, as rapidjson::Document does. The
 * serializer must match the derived type itself, because jspdlog looks it up by the exact type of the value.
 */
template <typename T, typename = void>
inline constexpr bool is_rapidjson_utf8_value_v = false;
template <typename T>
inline constexpr bool is_rapidjson_utf8_value_v<T, std::void_t<typename T::EncodingType, typename T::AllocatorType>> =
    std::conjunction_v<
        std::is_same<typename T::EncodingType, rapidjson::UTF8<char>>,
        std::is_base_of<rapidjson::GenericValue<typename T::EncodingType, typename T::AllocatorType>, T>>;

/** @brief Writes a RapidJSON string, which may hold null characters, so its length is taken from the value. */
template <typename Value>
void write_rapidjson_string(json_writer &w, const Value &s)
{
    w.value(std::string_view{s.GetString(), s.GetStringLength()});
}

/** @brief Writes the members of a RapidJSON object in their order, from the begin and end of its member iterators. */
template <typename It>
// NOLINTNEXTLINE(misc-no-recursion): nested values recurse, and json_writer limits their depth
void write_rapidjson_members(json_writer &w, It first, const It &last)
{
    w.begin_object();
    for (; first != last; ++first)
    {
        w.key(std::string_view{first->name.GetString(), first->name.GetStringLength()});
        w.value(first->value);
    }
    w.end_object();
}
} // namespace jspdlog::detail

/** @brief Writes a RapidJSON value or document with UTF-8 encoding, walking it through json_writer. */
template <typename T>
struct jspdlog::serializer<T, std::enable_if_t<jspdlog::detail::is_rapidjson_utf8_value_v<T>>>
{
    /** @brief Writes each part of the value. An object keeps its member order. */
    // NOLINTNEXTLINE(misc-no-recursion): nested values recurse, and json_writer limits their depth
    static void write(json_writer &w, const T &v)
    {
        // A value of a type that derives from GenericValue is written as the GenericValue it is.
        using value_type = rapidjson::GenericValue<typename T::EncodingType, typename T::AllocatorType>;
        const value_type &j = v;
        switch (j.GetType())
        {
        case rapidjson::kNullType:
            w.value(nullptr);
            break;
        case rapidjson::kFalseType:
            w.value(false);
            break;
        case rapidjson::kTrueType:
            w.value(true);
            break;
        case rapidjson::kStringType:
            detail::write_rapidjson_string(w, j);
            break;
        case rapidjson::kNumberType:
            if (j.IsInt64())
            {
                w.value(j.GetInt64());
            }
            else if (j.IsUint64())
            {
                w.value(j.GetUint64());
            }
            else
            {
                w.value(j.GetDouble());
            }
            break;
        case rapidjson::kArrayType:
            w.begin_array();
            for (auto it = j.Begin(); it != j.End(); ++it)
            {
                w.value(*it);
            }
            w.end_array();
            break;
        case rapidjson::kObjectType:
            detail::write_rapidjson_members(w, j.MemberBegin(), j.MemberEnd());
            break;
        }
    }
};

/** @brief Writes the object view that GetObject returns, in member order. */
template <bool Const, typename Value>
struct jspdlog::serializer<
    rapidjson::GenericObject<Const, Value>,
    std::enable_if_t<jspdlog::detail::is_rapidjson_utf8_value_v<Value>>>
{
    /** @brief Writes the members of the viewed object. */
    static void write(json_writer &w, const rapidjson::GenericObject<Const, Value> &o)
    {
        detail::write_rapidjson_members(w, o.MemberBegin(), o.MemberEnd());
    }
};

/** @brief Writes the array view that GetArray returns. */
template <bool Const, typename Value>
struct jspdlog::serializer<
    rapidjson::GenericArray<Const, Value>,
    std::enable_if_t<jspdlog::detail::is_rapidjson_utf8_value_v<Value>>>
{
    /** @brief Writes the elements of the viewed array. */
    static void write(json_writer &w, const rapidjson::GenericArray<Const, Value> &a)
    {
        w.begin_array();
        for (auto it = a.Begin(); it != a.End(); ++it)
        {
            w.value(*it);
        }
        w.end_array();
    }
};
