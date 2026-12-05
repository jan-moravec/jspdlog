/**
 * @file
 * @brief Makes every nlohmann::basic_json, such as nlohmann::json and nlohmann::ordered_json, a field value.
 *
 * Include it to log a JSON value of nlohmann/json 3.10 or newer as it is, in a braced list, a fields object, a
 * container or your own serializer. The header walks the value and writes each part through json_writer, so strings are
 * escaped as jspdlog escapes its own, invalid UTF-8 is replaced by U+FFFD, and an nlohmann::ordered_json keeps its
 * order. Numbers are written as jspdlog writes numbers, so NaN and infinity are null. A binary value is an object with
 * its bytes and subtype, as nlohmann/json dumps it.
 *
 * A discarded value, which a failed parse without exceptions returns, is written as null, also inside another value.
 *
 * Include this header in every translation unit that logs such values. Without it, jspdlog has no JSON form for them,
 * and the logging call does not compile.
 *
 * @code
 * #include <jspdlog/nlohmann.h>
 *
 * const nlohmann::json items = {"alpha", "beta"};
 * logger.info({"items", items}, "loaded");
 * // {...,"items":["alpha","beta"],"message":"loaded"}
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <nlohmann/json.hpp>

#include <string_view>
#include <type_traits>

namespace jspdlog::detail
{
/**
 * @brief Whether T is an nlohmann::basic_json, found through its public member types. A class derived from one does not
 * match, because the values its iterators yield are of the base.
 */
template <typename T, typename = void>
inline constexpr bool is_nlohmann_json_v = false;
template <typename T>
inline constexpr bool is_nlohmann_json_v<T, std::void_t<typename T::value_t, typename T::iterator>> =
    std::conjunction_v<
        std::is_same<typename T::value_t, nlohmann::json::value_t>,
        std::is_same<typename T::iterator::value_type, T>>;

/** @brief Views an nlohmann string, which may hold null characters, so its size is taken from the string. */
template <typename String>
std::string_view nlohmann_string_view(const String &s) noexcept
{
    return std::string_view{s.data(), s.size()};
}
} // namespace jspdlog::detail

/** @brief Writes any nlohmann::basic_json, walking it through json_writer. */
template <typename T>
struct jspdlog::serializer<T, std::enable_if_t<jspdlog::detail::is_nlohmann_json_v<T>>>
{
    /** @brief Writes each part of the value. A discarded value is null. */
    // NOLINTNEXTLINE(misc-no-recursion): json_writer limits the depth
    static void write(json_writer &w, const T &j)
    {
        switch (j.type())
        {
        case T::value_t::null:
        case T::value_t::discarded:
            w.value(nullptr);
            break;
        case T::value_t::boolean:
            w.value(static_cast<bool>(*j.template get_ptr<const typename T::boolean_t *>()));
            break;
        case T::value_t::number_integer:
            w.value(*j.template get_ptr<const typename T::number_integer_t *>());
            break;
        case T::value_t::number_unsigned:
            w.value(*j.template get_ptr<const typename T::number_unsigned_t *>());
            break;
        case T::value_t::number_float:
            w.value(*j.template get_ptr<const typename T::number_float_t *>());
            break;
        case T::value_t::string:
            w.value(detail::nlohmann_string_view(*j.template get_ptr<const typename T::string_t *>()));
            break;
        case T::value_t::array:
            w.begin_array();
            for (const T &element : j)
            {
                w.value(element);
            }
            w.end_array();
            break;
        case T::value_t::object:
            w.begin_object();
            for (auto it = j.begin(); it != j.end(); ++it)
            {
                w.key(detail::nlohmann_string_view(it.key()));
                w.value(it.value());
            }
            w.end_object();
            break;
        case T::value_t::binary:
            write_binary_(w, *j.template get_ptr<const typename T::binary_t *>());
            break;
        }
    }

private:
    /** @brief Writes a binary value in the form that nlohmann/json dumps it. */
    static void write_binary_(json_writer &w, const typename T::binary_t &binary)
    {
        w.begin_object();
        w.key("bytes");
        w.begin_array();
        for (const auto byte : binary)
        {
            w.value(static_cast<unsigned>(static_cast<unsigned char>(byte)));
        }
        w.end_array();
        w.key("subtype");
        if (binary.has_subtype())
        {
            w.value(binary.subtype());
        }
        else
        {
            w.value(nullptr);
        }
        w.end_object();
    }
};
