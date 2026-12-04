/**
 * @file
 * @brief Makes boost::json::value, boost::json::object, boost::json::array and boost::json::string field values.
 *
 * Include it to log a Boost.JSON value as it is, in a braced list, a fields object, a container or your own serializer.
 * The header walks the value and writes each part through json_writer, so strings are escaped as jspdlog escapes its
 * own, invalid UTF-8 is replaced by U+FFFD, and an object keeps its order. Integers stay integers, and NaN and infinity
 * are written as null.
 *
 * It needs only the headers of Boost.JSON 1.75 or newer. Your program links Boost.JSON as it does without jspdlog, or
 * uses it header-only.
 *
 * Include this header in every translation unit that logs such values. Without it, jspdlog has no JSON form for them,
 * and the logging call does not compile.
 *
 * @code
 * #include <jspdlog/boost_json.h>
 *
 * const boost::json::value items = {"alpha", "beta"};
 * logger.info({"items", items}, "loaded");
 * // {...,"items":["alpha","beta"],"message":"loaded"}
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <boost/json/array.hpp>
#include <boost/json/kind.hpp>
#include <boost/json/object.hpp>
#include <boost/json/string.hpp>
#include <boost/json/value.hpp>

#include <string_view>

/** @brief Writes a Boost.JSON string. It may hold null characters, so its size is taken from the string. */
template <>
struct jspdlog::serializer<boost::json::string>
{
    /** @brief Writes the string as a JSON string. */
    static void write(json_writer &w, const boost::json::string &s) { w.value(std::string_view{s.data(), s.size()}); }
};

/** @brief Writes a Boost.JSON array, element by element. */
template <>
struct jspdlog::serializer<boost::json::array>
{
    /** @brief Writes the elements in order. */
    // NOLINTNEXTLINE(misc-no-recursion): nested values recurse to their depth, as nested containers do in jspdlog.h
    static void write(json_writer &w, const boost::json::array &a)
    {
        w.begin_array();
        for (const boost::json::value &element : a)
        {
            w.value(element);
        }
        w.end_array();
    }
};

/** @brief Writes a Boost.JSON object in its order. */
template <>
struct jspdlog::serializer<boost::json::object>
{
    /** @brief Writes the members in order. */
    // NOLINTNEXTLINE(misc-no-recursion): nested values recurse to their depth, as nested containers do in jspdlog.h
    static void write(json_writer &w, const boost::json::object &o)
    {
        w.begin_object();
        for (const boost::json::key_value_pair &member : o)
        {
            const auto key = member.key();
            w.key(std::string_view{key.data(), key.size()});
            w.value(member.value());
        }
        w.end_object();
    }
};

/** @brief Writes any Boost.JSON value by its kind. */
template <>
struct jspdlog::serializer<boost::json::value>
{
    /** @brief Writes the value. Integers stay integers, and a double that is NaN or infinite is null. */
    // NOLINTNEXTLINE(misc-no-recursion): nested values recurse to their depth, as nested containers do in jspdlog.h
    static void write(json_writer &w, const boost::json::value &v)
    {
        switch (v.kind())
        {
        case boost::json::kind::null:
            w.value(nullptr);
            break;
        case boost::json::kind::bool_:
            w.value(v.get_bool());
            break;
        case boost::json::kind::int64:
            w.value(v.get_int64());
            break;
        case boost::json::kind::uint64:
            w.value(v.get_uint64());
            break;
        case boost::json::kind::double_:
            w.value(v.get_double());
            break;
        case boost::json::kind::string:
            w.value(v.get_string());
            break;
        case boost::json::kind::array:
            w.value(v.get_array());
            break;
        case boost::json::kind::object:
            w.value(v.get_object());
            break;
        }
    }
};
