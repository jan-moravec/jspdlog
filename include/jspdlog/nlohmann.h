/**
 * @file
 * @brief Makes every nlohmann::basic_json, such as nlohmann::json and nlohmann::ordered_json, a field value.
 *
 * Include it to log a JSON value of nlohmann/json 3.10 or newer as it is, in a braced list, a fields object, a
 * container or your own serializer. The value is dumped as compact text and written into the line unchanged, so it is
 * not escaped twice, and an nlohmann::ordered_json keeps its order. Invalid UTF-8 in its strings is replaced by U+FFFD,
 * as in every string jspdlog writes.
 *
 * A discarded value, which a failed parse without exceptions returns, is written as null. A discarded value nested
 * inside another value is not detected, and makes the line invalid.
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

#include <type_traits>

/** @brief Writes any nlohmann::basic_json as compact text. */
template <typename T>
struct jspdlog::serializer<T, std::enable_if_t<nlohmann::detail::is_basic_json<T>::value>>
{
    /** @brief Dumps the value without indentation. Valid UTF-8 stays as it is, and invalid UTF-8 is replaced. */
    static void write(json_writer &w, const T &j)
    {
        if (j.is_discarded())
        {
            // Its dump is the text <discarded>, which is not JSON.
            w.value(nullptr);
            return;
        }
        const auto text = j.dump(-1, ' ', false, T::error_handler_t::replace);
        w.raw({text.data(), text.size()});
    }
};
