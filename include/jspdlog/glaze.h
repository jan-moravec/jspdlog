/**
 * @file
 * @brief Makes the types that glaze writes as JSON objects field values: reflected aggregates, types with glz::meta and
 * glz::generic.
 *
 * Include it to log such a value as it is, in a braced list, a fields object, a container or your own serializer. The
 * header writes the value with glz::write and glaze's default options, except that control characters are escaped as
 * \\u00XX, so the value looks as glaze writes it, and inserts the text into the line. Invalid UTF-8 in that text is
 * replaced by U+FFFD, as in every string jspdlog writes.
 * If glaze reports an error, the serializer throws std::runtime_error with glaze's error message. In a braced list the
 * value then becomes the placeholder of a serializer that threw, while fields::insert, json_logger::with and
 * json_options::static_fields pass the exception on to the caller.
 *
 * The nesting limit of json_writer does not apply, because glaze writes the whole value. Check the depth of a
 * glz::generic parsed from untrusted input before logging it.
 *
 * glaze needs C++23, and so does this header. It is tested with glaze 9.1.
 *
 * Types that jspdlog already writes keep jspdlog's form: standard containers, strings, optionals, variants, tuples,
 * durations, time points, paths, exceptions, enums and your own types with a jspdlog_serialize function. An enum with
 * glz::meta is written by jspdlog on its own, and by glaze as a member of a type glaze writes. A type that has a
 * jspdlog::serializer specialization of its own must not also match this one, or the two are ambiguous.
 *
 * Include this header in every translation unit that logs such values. Without it, jspdlog has no JSON form for them,
 * and the logging call does not compile.
 *
 * @code
 * #include <jspdlog/glaze.h>
 *
 * struct limits
 * {
 *     int soft = 10;
 *     int hard = 100;
 * };
 *
 * logger.info({"limits", limits{}}, "loaded");
 * // {...,"limits":{"soft":10,"hard":100},"message":"loaded"}
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#ifdef _MSVC_LANG
#if _MSVC_LANG <= 202002L
#error "jspdlog/glaze.h needs C++23, as glaze does"
#endif
#elif __cplusplus <= 202002L
#error "jspdlog/glaze.h needs C++23, as glaze does"
#endif

#include <jspdlog/jspdlog.h>

#include <glaze/json.hpp>

#include <exception>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>

namespace jspdlog::detail
{
/**
 * @brief Whether glaze writes T as an object of its own, and jspdlog has no form for it. The checks after the glaze
 * ones keep the forms that jspdlog gives to standard types and to types with a jspdlog_serialize function. A reflected
 * type that can be called without arguments is a lazy functor and stays with jspdlog, as it does without glaze.h. A
 * type with an explicit glz::meta stays with glaze, because its author chose that.
 */
template <typename T>
inline constexpr bool is_glaze_value_v =
    ((glz::reflectable<T> && !std::is_invocable_v<T &>) || glz::glaze_t<T>) && !std::is_enum_v<T> &&
    !has_adl_serialize_v<T> && !std::is_base_of_v<std::exception, T> &&
    !std::is_convertible_v<const T &, std::string_view> && !is_optional_v<T> && !is_variant_v<T> && !is_duration_v<T> &&
    !is_time_point_v<T> && !is_path_v<T> && !is_tuple_like_v<T> && !is_string_keyed_map_v<T> && !is_range_v<T>;

/**
 * @brief Replaces each maximal invalid UTF-8 subsequence of JSON text with U+FFFD. Bytes of 0x80 or more appear only
 * inside strings of valid JSON, so the text stays valid JSON. Valid text is left as it is, without a copy.
 */
inline void replace_invalid_utf8(std::string &text)
{
    static constexpr unsigned FIRST_NON_ASCII = 0x80U;
    static constexpr std::string_view REPLACEMENT = "\xEF\xBF\xBD";
    const auto *const begin = reinterpret_cast<const unsigned char *>(text.data());
    const auto *const end = begin + text.size();
    const auto *p = begin;
    const auto *run = begin; // Start of the bytes not yet copied to out.
    std::string out;
    bool replaced = false;
    while (p != end)
    {
        if (*p < FIRST_NON_ASCII)
        {
            ++p;
            continue;
        }
        const utf8_step step = next_utf8(p, end);
        if (!step.valid)
        {
            if (!replaced)
            {
                out.reserve(text.size() + REPLACEMENT.size());
                replaced = true;
            }
            out.append(reinterpret_cast<const char *>(run), static_cast<std::size_t>(p - run));
            out.append(REPLACEMENT);
            run = p + step.size;
        }
        p += step.size;
    }
    if (replaced)
    {
        out.append(reinterpret_cast<const char *>(run), static_cast<std::size_t>(end - run));
        text.swap(out);
    }
}

/**
 * @brief The glaze options for writing a value. glaze leaves control characters without a short escape raw by default,
 * which makes the line invalid JSON, so they are escaped as \\u00XX.
 */
struct glaze_write_options : glz::opts
{
    bool escape_control_characters = true;
};
} // namespace jspdlog::detail

/** @brief Writes a value that glaze writes as JSON, with glz::write and glaze_write_options. */
template <typename T>
struct jspdlog::serializer<T, std::enable_if_t<jspdlog::detail::is_glaze_value_v<T>>>
{
    /** @brief Writes the text from glz::write, or throws its error. */
    static void write(json_writer &w, const T &v)
    {
        auto text = glz::write<detail::glaze_write_options{}>(v);
        if (!text)
        {
            throw std::runtime_error("glaze: " + glz::format_error(text.error()));
        }
        detail::replace_invalid_utf8(*text);
        w.raw(*text);
    }
};
