/**
 * @file
 * @brief JSON-lines logging on top of spdlog, in a single header.
 *
 * A json_logger wraps an spdlog::logger and writes JSON objects with typed fields, one per line. The caller adds fields
 * per call or binds them to a child logger. It works with spdlog v1.x (1.12 or newer) and v2.x, and keeps spdlog's
 * sinks, levels and async support.
 *
 * @code
 * jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
 * logger.info({"user_id", 42}, "hello {}", "world");
 * // {"timestamp":"2026-05-13T08:00:00.000+02:00","logger":"app","level":"info","process":1234,"thread":5678,
 * //  "user_id":42,"message":"hello world"}
 * @endcode
 *
 * Field values keep their JSON type. Besides numbers, booleans, strings and null, that covers std::optional, enums,
 * durations and time points, ranges, maps, tuples and variants, nested up to 256 objects and arrays deep. Add your own
 * types with a jspdlog_serialize function next to the type, or a specialization of jspdlog::serializer.
 *
 * This header needs nothing but spdlog and defines no logging macros. Optional headers build on it. jspdlog/macros.h
 * has level macros that skip work, jspdlog/presets.h has options for common log schemas, jspdlog/error_handler.h
 * reports logging errors as JSON, jspdlog/factories.h creates loggers with a ready-made sink, jspdlog/trace.h binds a
 * W3C trace context to a logger and jspdlog/testing.h keeps lines in memory for tests. jspdlog/nlohmann.h,
 * jspdlog/rapidjson.h and jspdlog/boost_json.h make the values of those JSON libraries field values, and
 * jspdlog/glaze.h the types that glaze writes.
 *
 * A json_formatter renders the whole line from the spdlog message. That is the header fields, the call site if enabled,
 * the static fields of its options, the fields of the call and the message. A json_logger hands it the fields, the
 * exception of the call and the message in a payload that starts with a random token, which the formatter recognizes.
 * Each copy of this header has its own token. There is one copy in an executable, and one in each shared library that
 * does not share its symbols. Any other message, such as one logged directly on the underlying spdlog::logger, by a
 * macro or by third-party code, is escaped into the message field.
 *
 * The json_options belong to a sink, and only its json_formatter applies them. That is why the payload keeps the
 * exception of a call apart from the fields, and the formatter writes it under the exception keys of its options. So
 * json_formatter writes valid JSON and UTF-8, replacing invalid bytes in escaped strings with U+FFFD. Raw JSON and
 * custom serializers must supply valid values. install_json_formatter also formats lines from loggers that jspdlog
 * does not wrap. A sink that writes the raw payload instead of the formatted line shows the payload protocol, which is
 * not JSON.
 *
 * Logging calls are noexcept. A sink, flush or allocation error goes to the error handler of the spdlog::logger, and
 * the line is dropped. A value, exception or message that fails becomes a placeholder.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

/** @brief Major version of jspdlog. */
#define JSPDLOG_VERSION_MAJOR 0
/** @brief Minor version of jspdlog. */
#define JSPDLOG_VERSION_MINOR 10
/** @brief Patch version of jspdlog. */
#define JSPDLOG_VERSION_PATCH 0
/** @brief The version as one number, major * 10000 + minor * 100 + patch, for #if comparisons. */
#define JSPDLOG_VERSION ((JSPDLOG_VERSION_MAJOR * 10000) + (JSPDLOG_VERSION_MINOR * 100) + JSPDLOG_VERSION_PATCH)

// Checked before any include. Without exceptions, spdlog's headers would fail first, with messages that do not name the
// cause.
#if !defined(__cpp_exceptions) && !defined(_CPPUNWIND)
#error "jspdlog needs C++ exceptions: its constructors throw, and it catches what a serializer throws"
#endif
#ifdef SPDLOG_NO_EXCEPTIONS
#error "jspdlog does not support SPDLOG_NO_EXCEPTIONS: an error while formatting a line would leave the logging call"
#endif

/** @brief Keeps a function out of line, so that the level check of a logging call stays small enough to inline. */
#ifdef _MSC_VER
#define JSPDLOG_DETAIL_NOINLINE __declspec(noinline)
#else
#define JSPDLOG_DETAIL_NOINLINE __attribute__((noinline))
#endif

#include <spdlog/version.h>

#if SPDLOG_VER_MAJOR >= 2
#define JSPDLOG_DETAIL_STD_FORMAT 0
#include <fmt/format.h>
/** @brief 1 when building against spdlog v2.x, 0 for v1.x. */
#define JSPDLOG_SPDLOG_V2 1
#else
#if SPDLOG_VERSION < 11200
#error "jspdlog requires spdlog >= 1.12 (or v2.x)"
#endif
#ifdef SPDLOG_USE_STD_FORMAT
// spdlog v1 formats with std::format, which needs C++20. spdlog v2 has no such mode.
#if __cplusplus < 202002L && !(defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
#error "jspdlog with SPDLOG_USE_STD_FORMAT needs C++20 for <format>"
#endif
#define JSPDLOG_DETAIL_STD_FORMAT 1
#else
#define JSPDLOG_DETAIL_STD_FORMAT 0
#endif
#include <spdlog/fmt/fmt.h>
#define JSPDLOG_SPDLOG_V2 0
#endif

#include <spdlog/common.h>
#include <spdlog/details/os.h>
#include <spdlog/formatter.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/sink.h>

#if JSPDLOG_DETAIL_STD_FORMAT && !defined(__cpp_lib_format)
#error "jspdlog with SPDLOG_USE_STD_FORMAT needs a standard library with <format>"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <ratio>
#if __has_include(<source_location>) &&                                                                                \
    (__cplusplus >= 202002L || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L))
#include <source_location>
#endif
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <utility>
#include <variant>
#include <vector>

#ifndef _WIN32
#include <pthread.h>
#endif

#if defined(__GNUC__) && __has_include(<cxxabi.h>)
#include <cxxabi.h>
#define JSPDLOG_DETAIL_HAS_CXXABI 1
#else
#define JSPDLOG_DETAIL_HAS_CXXABI 0
#endif

#ifndef JSPDLOG_ASSERT
#include <cassert>
/**
 * @brief Called with a condition that must hold and a message.
 *
 * Debug builds use it to find misuse of json_writer, a null pointer as a field key, and before C++20 a format string
 * with fewer replacement fields than arguments. Define it before including jspdlog to use your own handler, for example
 * one that logs. With NDEBUG, the default expands to nothing and the condition is not evaluated. Keys that a line has
 * twice are not found here but through json_options::on_duplicate_key.
 *
 * Inline functions of the header use it, so as with assert, the macro and NDEBUG must be the same in every translation
 * unit of a program. Otherwise the program breaks the one definition rule.
 *
 * Two checks depend on the text of a line, not on the program. They report a payload with the token of another module
 * and a payload of another jspdlog version. Text logged through a plain spdlog logger can trigger them, so a handler
 * that runs in production should not abort on them. Both messages start with "jspdlog: a payload".
 */
#define JSPDLOG_ASSERT(cond, msg) assert((cond) && (msg))
// Set where JSPDLOG_ASSERT is the default, which does nothing with NDEBUG.
#define JSPDLOG_DETAIL_DEFAULT_ASSERT
#endif

// 1 when run-time type information is available, so the dynamic type of an exception can be named.
#if defined(__cpp_rtti) || defined(__GXX_RTTI) || defined(_CPPRTTI)
#define JSPDLOG_DETAIL_HAS_RTTI 1
#else
#define JSPDLOG_DETAIL_HAS_RTTI 0
#endif

/** @brief Marks a function of a rare path, which is not inlined, so that it does not slow down its caller. */
#ifdef __GNUC__
#define JSPDLOG_DETAIL_COLD __attribute__((cold, noinline))
#elif defined(_MSC_VER)
#define JSPDLOG_DETAIL_COLD __declspec(noinline)
#else
#define JSPDLOG_DETAIL_COLD
#endif

// Marks a constructor parameter that the object refers to, so that Clang warns about an object that outlives it.
#ifdef __clang__
#if __has_cpp_attribute(clang::lifetimebound)
#define JSPDLOG_DETAIL_LIFETIMEBOUND [[clang::lifetimebound]]
#endif
#endif
#ifndef JSPDLOG_DETAIL_LIFETIMEBOUND
#define JSPDLOG_DETAIL_LIFETIMEBOUND
#endif

#ifdef __cpp_consteval
// consteval where the compiler has it, else constexpr. That is a compile-time check in C++20, and a run-time one in
// C++17.
#define JSPDLOG_DETAIL_CONSTEVAL consteval
#else
#define JSPDLOG_DETAIL_CONSTEVAL constexpr
#endif

#if JSPDLOG_DETAIL_STD_FORMAT
// What a format-string constructor is declared with. That is {fmt}'s own switch, or consteval for std::format.
#define JSPDLOG_DETAIL_FORMAT_CONSTEVAL JSPDLOG_DETAIL_CONSTEVAL
#else
#define JSPDLOG_DETAIL_FORMAT_CONSTEVAL FMT_CONSTEVAL
#endif

// 1 when JSPDLOG_DETAIL_FORMAT_CONSTEVAL is consteval. {fmt} leaves FMT_CONSTEVAL empty on some compilers that have
// consteval, so __cpp_consteval does not tell. The expanded macro is pasted to a name that is defined for each value.
// NOLINTBEGIN(readability-identifier-naming): each name ends in the keyword that is pasted to it
#define JSPDLOG_DETAIL_IS_CONSTEVAL_KEYWORD_consteval 1
#define JSPDLOG_DETAIL_IS_CONSTEVAL_KEYWORD_constexpr 0
// NOLINTEND(readability-identifier-naming)
#define JSPDLOG_DETAIL_IS_CONSTEVAL_KEYWORD_ 0
#define JSPDLOG_DETAIL_IS_CONSTEVAL_(keyword) JSPDLOG_DETAIL_IS_CONSTEVAL_KEYWORD_##keyword
#define JSPDLOG_DETAIL_IS_CONSTEVAL(keyword) JSPDLOG_DETAIL_IS_CONSTEVAL_(keyword)
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4003) // An empty macro argument is valid C++, which MSVC warns about.
#endif
#if JSPDLOG_DETAIL_IS_CONSTEVAL(JSPDLOG_DETAIL_FORMAT_CONSTEVAL)
#define JSPDLOG_DETAIL_FORMAT_IS_CONSTEVAL 1
#else
#define JSPDLOG_DETAIL_FORMAT_IS_CONSTEVAL 0
#endif
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace jspdlog
{

/**
 * @brief The log level type of the spdlog in use.
 *
 * Spelling a level as jspdlog::level::info works with both spdlog v1, where the type is the unscoped enum
 * spdlog::level::level_enum, and spdlog v2, where it is the scoped enum spdlog::level.
 */
#if JSPDLOG_SPDLOG_V2
using spdlog::level;
#else
using level = spdlog::level::level_enum;
#endif

/**
 * @brief Reads a level from its name, such as one set in an environment variable or a configuration file.
 *
 * Accepts trace, debug, info, warn, warning, err, error, critical and off, in any ASCII case. Anything else gives an
 * empty optional, so a typo cannot turn logging off, as it does with spdlog's from_str. It works the same on spdlog v1
 * and v2.
 *
 * @code
 * logger.set_level(jspdlog::level_from_name(config.log_level).value_or(jspdlog::level::info));
 * @endcode
 */
[[nodiscard]] constexpr std::optional<level> level_from_name(std::string_view name) noexcept
{
    // Whether name equals lower, a lowercase name, in any ASCII case.
    const auto is = [name](std::string_view lower) {
        if (name.size() != lower.size())
        {
            return false;
        }
        std::size_t at = 0;
        for (const char c : name)
        {
            if ((c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c) != lower[at])
            {
                return false;
            }
            ++at;
        }
        return true;
    };
    if (is("trace"))
    {
        return level::trace;
    }
    if (is("debug"))
    {
        return level::debug;
    }
    if (is("info"))
    {
        return level::info;
    }
    if (is("warn") || is("warning"))
    {
        return level::warn;
    }
    if (is("err") || is("error"))
    {
        return level::err;
    }
    if (is("critical"))
    {
        return level::critical;
    }
    if (is("off"))
    {
        return level::off;
    }
    return std::nullopt;
}

/**
 * @brief The level named by an environment variable, or an empty optional when it is unset or names no level.
 *
 * It returns what level_from_name returns for the value, so a typo keeps your default. On MSVC it reads the variable
 * with _dupenv_s, which avoids the deprecation warning of std::getenv. Like std::getenv, it must not run while another
 * thread changes the environment. A null name gives an empty optional.
 *
 * @code
 * logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));
 * @endcode
 */
[[nodiscard]] inline std::optional<level> level_from_env(const char *name) noexcept
{
    if (name == nullptr)
    {
        return std::nullopt;
    }
#ifdef _MSC_VER
    char *copy = nullptr;
    std::size_t size = 0;
    if (_dupenv_s(&copy, &size, name) != 0 || copy == nullptr)
    {
        return std::nullopt;
    }
    const std::optional<level> result = level_from_name(copy);
    std::free(copy); // NOLINT(cppcoreguidelines-no-malloc,cppcoreguidelines-owning-memory)
    return result;
#else
    const char *value = std::getenv(name); // NOLINT(concurrency-mt-unsafe): the documented caller contract
    return value == nullptr ? std::nullopt : level_from_name(value);
#endif
}

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief The number of levels, from trace to off. */
inline constexpr std::size_t LEVEL_COUNT = 7;
/** @brief The OpenTelemetry severity number of each level's range, from trace to off. */
inline constexpr std::array<int, LEVEL_COUNT> DEFAULT_SEVERITY_NUMBERS = {1, 5, 9, 13, 17, 21, 0};
} // namespace detail

/** @brief How the timestamp of a line is written, as set in json_options::timestamp. */
enum class timestamp_format
{
    /** @brief RFC 3339 string with milliseconds, "2026-11-23T08:00:00.123+01:00". The default. */
    rfc3339_millis,
    /** @brief RFC 3339 string with microseconds. */
    rfc3339_micros,
    /** @brief RFC 3339 string with nanoseconds. The digits below the clock's resolution are zero. */
    rfc3339_nanos,
    /** @brief Milliseconds since the Unix epoch, as a number. timestamp_options::time_type does not apply. */
    epoch_millis,
};

/**
 * @brief A JSON value that is already serialized, written to the line unchanged.
 *
 * Use it to log arrays or objects produced by a JSON library. jspdlog does not check the text, neither as JSON nor as
 * UTF-8, so the caller must make sure it is valid JSON in valid UTF-8. An empty value, or one of only white space, is
 * written as null. Each CR and LF is written as a space, so indented JSON such as items.dump(2) stays on one line.
 *
 * @code
 * logger.info({"items", jspdlog::raw_json{items.dump()}}, "loaded");
 * @endcode
 */
struct raw_json
{
    /** @brief The serialized JSON text. */
    std::string value;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/**
 * @brief How a wrapper such as masked holds its argument. An lvalue is held by reference, and a temporary is moved in
 * by value.
 *
 * So a lazy value that returns a wrapper around a temporary does not refer to something that is gone. Copying lvalues
 * too would cost a copy on every call, even at a disabled level, where the wrapper is still created.
 */
template <typename T>
using held_t = std::conditional_t<
    std::is_lvalue_reference_v<T>,
    const std::remove_reference_t<T> &,
    std::remove_cv_t<std::remove_reference_t<T>>>;
} // namespace detail

/** @brief A value that is not logged, made by redacted. It is written as the string "[redacted]". */
struct redacted_value
{
};

/**
 * @brief Hides a value that must not be logged. The field stays in the line with the value "[redacted]".
 *
 * The key stays, so searches for it still work. The value is neither stored nor read.
 *
 * @code
 * logger.info({"email", jspdlog::redacted(email)}, "signed up"); // "email":"[redacted]"
 * @endcode
 */
template <typename T>
[[nodiscard]] constexpr redacted_value redacted(const T & /*value*/) noexcept
{
    return {};
}

/** @brief A text of which only the end is logged, made by masked. */
template <typename Text>
struct masked_value
{
    /** @brief The text, or a reference to it. */
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): an lvalue argument, which outlives this
    Text text;
    /** @brief How many characters at the end are written as they are. */
    std::size_t keep_last;
};

/**
 * @brief Logs only the last keep_last characters of a text, and writes every other character as *.
 *
 * It counts code points, so a character of several bytes is never cut. Each byte of invalid UTF-8 counts as one
 * character. A text of keep_last characters or fewer is masked completely. A longer text always shows its last
 * keep_last characters, so keep_last must be well below the length of the shortest secret. The length of the text shows
 * in the line. A null C string is written as null.
 *
 * An lvalue is held by reference and must outlive the result, which is always true within a logging call. A temporary
 * is moved into the result. So a lazy value that returns the result must wrap a temporary, as in masked(load_card(),
 * 4), or a variable that outlives the call, never its own local variable.
 *
 * @code
 * logger.info({"card", jspdlog::masked(card, 4)}, "charged"); // "card":"************4242"
 * @endcode
 */
template <
    typename Text,
    std::enable_if_t<std::is_convertible_v<const std::remove_reference_t<Text> &, std::string_view>, int> = 0>
[[nodiscard]] masked_value<detail::held_t<Text>> masked(Text &&text, std::size_t keep_last)
{
    return {std::forward<Text>(text), keep_last};
}

/** @brief Bytes written as lowercase hex, made by as_hex. */
template <typename Bytes>
struct hex_value
{
    /** @brief The bytes, or a reference to them. */
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): an lvalue argument, which outlives this
    Bytes bytes;
};

/** @brief Bytes written as Base64, made by as_base64. */
template <typename Bytes>
struct base64_value
{
    /** @brief The bytes, or a reference to them. */
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): an lvalue argument, which outlives this
    Bytes bytes;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief Whether a type is std::byte, unsigned char or char. */
template <typename T>
inline constexpr bool is_byte_v =
    std::is_same_v<T, std::byte> || std::is_same_v<T, unsigned char> || std::is_same_v<T, char>;

/** @brief Whether a type is a contiguous range of bytes, with std::data and std::size. */
template <typename T, typename = void>
inline constexpr bool is_byte_range_v = false;
template <typename T>
inline constexpr bool is_byte_range_v<
    T,
    std::void_t<decltype(std::data(std::declval<const T &>())), decltype(std::size(std::declval<const T &>()))>> =
    is_byte_v<std::remove_cv_t<std::remove_pointer_t<decltype(std::data(std::declval<const T &>()))>>>;
} // namespace detail

/**
 * @brief Writes bytes as a string of lowercase hex, two digits per byte, instead of an array of numbers.
 *
 * Takes any contiguous range of std::byte, unsigned char or char, such as a std::vector, a std::array, a std::span or a
 * std::string. Every element is a byte, so a char array is written whole, with its null characters. An lvalue is held
 * by reference and must outlive the result, which is always true within a logging call. A temporary is moved into the
 * result. So a lazy value that returns the result must wrap a temporary or a variable that outlives the call, never its
 * own local variable.
 *
 * @code
 * logger.debug({"frame", jspdlog::as_hex(bytes)}); // "frame":"0a1bff"
 * @endcode
 */
template <typename Bytes>
[[nodiscard]] hex_value<detail::held_t<Bytes>> as_hex(Bytes &&bytes)
{
    static_assert(
        detail::is_byte_range_v<std::remove_cv_t<std::remove_reference_t<Bytes>>>,
        "jspdlog: as_hex takes a contiguous range of std::byte, unsigned char or char"
    );
    return {std::forward<Bytes>(bytes)};
}

/**
 * @brief Writes bytes as a Base64 string, with the standard alphabet and padding of RFC 4648.
 *
 * It takes the same arguments as as_hex, and holds them in the same way.
 *
 * @code
 * logger.debug({"frame", jspdlog::as_base64(bytes)}); // "frame":"Chv/"
 * @endcode
 */
template <typename Bytes>
[[nodiscard]] base64_value<detail::held_t<Bytes>> as_base64(Bytes &&bytes)
{
    static_assert(
        detail::is_byte_range_v<std::remove_cv_t<std::remove_reference_t<Bytes>>>,
        "jspdlog: as_base64 takes a contiguous range of std::byte, unsigned char or char"
    );
    return {std::forward<Bytes>(bytes)};
}

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/** @brief The result of checking one UTF-8 sequence. */
struct utf8_step
{
    /** @brief Whether the bytes form one valid code point. */
    bool valid;
    /** @brief The bytes consumed. That is the sequence, or its maximal invalid subpart, which is at least one byte. */
    std::size_t size;
};

/**
 * @brief Checks the sequence that starts at p, a byte of 0x80 or more, where end is the end of the text.
 *
 * An invalid sequence consumes its maximal subpart, as the Unicode standard recommends for U+FFFD substitution.
 */
inline utf8_step next_utf8(const unsigned char *p, const unsigned char *end) noexcept
{
    // A sequence is a lead byte in [first, last], then len - 1 continuation bytes. The second byte has the range
    // [lo, hi], which excludes overlong forms, surrogates and code points above U+10FFFF. The rows are the Unicode
    // table of well-formed byte sequences.
    struct lead_range
    {
        unsigned first;
        unsigned last;
        std::size_t len;
        unsigned lo;
        unsigned hi;
    };
    static constexpr unsigned CONTINUATION_MIN = 0x80U;
    static constexpr unsigned CONTINUATION_MAX = 0xBFU;
    static constexpr lead_range LEADS[] = {
        {0xC2U, 0xDFU, 2, 0x80U, 0xBFU},
        {0xE0U, 0xE0U, 3, 0xA0U, 0xBFU},
        {0xE1U, 0xECU, 3, 0x80U, 0xBFU},
        {0xEDU, 0xEDU, 3, 0x80U, 0x9FU},
        {0xEEU, 0xEFU, 3, 0x80U, 0xBFU},
        {0xF0U, 0xF0U, 4, 0x90U, 0xBFU},
        {0xF1U, 0xF3U, 4, 0x80U, 0xBFU},
        {0xF4U, 0xF4U, 4, 0x80U, 0x8FU},
    };
    const unsigned b0 = p[0];
    const lead_range *lead = nullptr;
    for (const lead_range &row : LEADS)
    {
        if (b0 >= row.first && b0 <= row.last)
        {
            lead = &row;
            break;
        }
    }
    if (lead == nullptr)
    {
        return {false, 1}; // 80 to C1 and F5 to FF never start a sequence.
    }
    for (std::size_t i = 1; i < lead->len; ++i)
    {
        if (p + i == end)
        {
            return {false, i};
        }
        const unsigned b = p[i];
        const unsigned min = i == 1 ? lead->lo : CONTINUATION_MIN;
        const unsigned max = i == 1 ? lead->hi : CONTINUATION_MAX;
        if (b < min || b > max)
        {
            return {false, i};
        }
    }
    return {true, lead->len};
}

/** @brief The lowercase hexadecimal digits, indexed by their value. */
inline constexpr std::string_view HEX_DIGITS = "0123456789abcdef";

/**
 * @brief Appends text to a buffer unchanged. The buffer can be a std::string or an spdlog memory buffer.
 *
 * It copies with memcpy, because the append function of {fmt}'s buffer copies one byte at a time, and a line is made of
 * many appended parts.
 */
template <typename Buffer>
void append(Buffer &out, std::string_view s)
{
    if constexpr (std::is_same_v<Buffer, std::string>)
    {
        out.append(s);
    }
    else if (!s.empty()) // an empty view can hold a null pointer, which memcpy does not take
    {
        const std::size_t at = out.size();
        out.resize(at + s.size());
        std::memcpy(out.data() + at, s.data(), s.size());
    }
}

/**
 * @brief Whether eight bytes are all plain, which means ASCII from the space up, other than a quote or a backslash.
 *
 * It tests the bytes at once, in one integer. Subtracting sets the high bit of a byte below 0x20, and of a byte that
 * equals the quote or the backslash, which the exclusive or turns into zero. A borrow only starts at a byte that is not
 * plain, so it never changes the answer. The order of the bytes in the integer does not matter.
 */
inline bool is_plain_word(const char *p) noexcept
{
    static constexpr std::uint64_t EACH_BYTE = 0x0101010101010101U;
    static constexpr std::uint64_t FIRST_PRINTABLE = 0x20U;
    static constexpr std::uint64_t HIGH_BIT = 0x80U;
    std::uint64_t word = 0;
    std::memcpy(&word, p, sizeof(word));
    const std::uint64_t control = word - (EACH_BYTE * FIRST_PRINTABLE);
    const std::uint64_t quote = (word ^ (EACH_BYTE * std::uint64_t{'"'})) - EACH_BYTE;
    const std::uint64_t backslash = (word ^ (EACH_BYTE * std::uint64_t{'\\'})) - EACH_BYTE;
    return ((word | control | quote | backslash) & (EACH_BYTE * HIGH_BIT)) == 0;
}

/**
 * @brief Skips whole words of plain bytes. It stops at the first word that has another byte, or when fewer than eight
 * bytes are left, so the bytes after it can still be plain.
 */
inline const char *skip_plain_words(const char *p, const char *end) noexcept
{
    static constexpr std::ptrdiff_t WORD_SIZE = sizeof(std::uint64_t);
    while (end - p >= WORD_SIZE && is_plain_word(p))
    {
        p += WORD_SIZE;
    }
    return p;
}

/** @brief Appends the JSON escape sequence of a quote, a backslash or a control character. */
template <typename Buffer>
void append_escape(Buffer &out, unsigned c)
{
    static constexpr unsigned NIBBLE_BITS = 4U;
    static constexpr unsigned NIBBLE_MASK = 0xFU;
    out.push_back('\\');
    switch (c)
    {
    case '"':
        out.push_back('"');
        break;
    case '\\':
        out.push_back('\\');
        break;
    case '\b':
        out.push_back('b');
        break;
    case '\f':
        out.push_back('f');
        break;
    case '\n':
        out.push_back('n');
        break;
    case '\r':
        out.push_back('r');
        break;
    case '\t':
        out.push_back('t');
        break;
    default:
        out.push_back('u');
        out.push_back('0');
        out.push_back('0');
        out.push_back(HEX_DIGITS[c >> NIBBLE_BITS]);
        out.push_back(HEX_DIGITS[c & NIBBLE_MASK]);
        break;
    }
}

/**
 * @brief Appends text to a buffer as a quoted JSON string.
 *
 * Quotes, backslashes and control characters are escaped. Bytes of 0x80 or more are checked as UTF-8, and each maximal
 * invalid subsequence is replaced by U+FFFD. The buffer can be a std::string or an spdlog memory buffer.
 */
template <typename Buffer>
void append_json_quoted(Buffer &out, std::string_view s)
{
    static constexpr unsigned FIRST_PRINTABLE = 0x20U; // Bytes below this are control characters.
    static constexpr unsigned FIRST_NON_ASCII = 0x80U;
    static constexpr std::ptrdiff_t LONG_RUN = 8; // Bytes from which copying and skipping in bulk pays off.
    out.push_back('"');
    const char *run = s.data(); // Start of the bytes not yet copied.
    const char *const end = s.data() + s.size();
    // Most texts have nothing to escape, so whole words are skipped first. From the first special byte on, every byte
    // is tested, which is faster for text with many of them, such as Japanese or JSON. An escaped byte after a long
    // run, such as the line break of a stack trace, suggests another long run, so whole words are skipped again.
    for (const char *p = skip_plain_words(run, end); p != end; ++p)
    {
        const unsigned c = static_cast<unsigned char>(*p);
        if (c >= FIRST_NON_ASCII)
        {
            const auto *const up = reinterpret_cast<const unsigned char *>(p);
            const utf8_step step = next_utf8(up, reinterpret_cast<const unsigned char *>(end));
            if (!step.valid)
            {
                out.append(run, p);
                append(out, std::string_view{"\xEF\xBF\xBD"});
                run = p + step.size;
            }
            p += step.size - 1; // Valid sequences stay in the copied run.
            continue;
        }
        if (c >= FIRST_PRINTABLE && c != '"' && c != '\\')
        {
            continue;
        }
        if (p - run < LONG_RUN)
        {
            out.append(run, p); // faster than a call to memcpy for a few bytes
            append_escape(out, c);
            run = p + 1;
        }
        else
        {
            append(out, std::string_view{run, static_cast<std::size_t>(p - run)});
            append_escape(out, c);
            run = p + 1;
            p = skip_plain_words(run, end) - 1; // the loop goes on at the byte after it
        }
    }
    append(out, std::string_view{run, static_cast<std::size_t>(end - run)});
    out.push_back('"');
}

/**
 * @brief Whether escaping leaves a key unchanged, because it is valid UTF-8 with no quote, backslash or control
 * character.
 *
 * Option keys and the keys of a fields object must pass, so that the keys of a line are exactly the texts that were
 * given.
 */
inline bool is_plain_key(std::string_view key) noexcept
{
    constexpr unsigned FIRST_PRINTABLE = 0x20U; // Bytes below this are control characters.
    constexpr unsigned FIRST_NON_ASCII = 0x80U;
    const auto *p = reinterpret_cast<const unsigned char *>(key.data());
    const auto *const end = p + key.size();
    while (p != end)
    {
        if (*p >= FIRST_NON_ASCII)
        {
            const utf8_step step = next_utf8(p, end);
            if (!step.valid)
            {
                return false;
            }
            p += step.size;
            continue;
        }
        if (*p < FIRST_PRINTABLE || *p == '"' || *p == '\\')
        {
            return false;
        }
        ++p;
    }
    return true;
}

/**
 * @brief Throws std::invalid_argument for a key of a fields object that is_plain_key rejects.
 *
 * The message shows the key escaped, because the key holds characters that a message should not.
 */
inline void require_plain_field_key(std::string_view key)
{
    if (!is_plain_key(key))
    {
        std::string text = "jspdlog: field key ";
        append_json_quoted(text, key);
        text += " is not written as it is given; use a key without quotes, backslashes, control characters or invalid "
                "UTF-8, or put such names in a map value";
        throw std::invalid_argument(text);
    }
}

/** @brief Whether a type is an array of char, such as a string literal or a buffer. */
template <typename T>
inline constexpr bool is_char_array_v =
    std::is_array_v<T> && std::is_same_v<std::remove_cv_t<std::remove_extent_t<T>>, char>;

/** @brief Views a char array up to its first null character, or to its end when it has none. */
template <typename A>
std::string_view char_array_view(const A &array) noexcept
{
    const char *const begin = std::begin(array);
    constexpr std::size_t SIZE = std::extent_v<A>;
// A literal must cost nothing here, because its length is known at compile time. GCC and Clang work that out for
// memchr. MSVC does it only for the length of a C string, which an array that ends in a null character holds.
#ifdef _MSC_VER
    if (begin[SIZE - 1] == '\0')
    {
        return std::string_view{begin};
    }
#endif
    const auto *const end = static_cast<const char *>(std::memchr(begin, 0, SIZE));
    return std::string_view{begin, end != nullptr ? static_cast<std::size_t>(end - begin) : SIZE};
}

/**
 * @brief Views a field key. A char array of a known size ends at its first null character or at its end, so a buffer
 * that holds no null character is not read past.
 *
 * A null char pointer is a failed assert and the key "null", as a null char pointer value is written as null.
 *
 * It is noexcept because logging calls are, so a key type whose conversion to std::string_view throws ends the program.
 */
template <typename K>
std::string_view key_view(K &key) noexcept
{
    if constexpr (is_char_array_v<std::remove_cv_t<K>> && std::extent_v<K> != 0)
    {
        return char_array_view(key);
    }
    else if constexpr (
        std::is_pointer_v<std::remove_cv_t<K>> &&
        std::is_same_v<std::remove_cv_t<std::remove_pointer_t<std::remove_cv_t<K>>>, char>
    )
    {
        JSPDLOG_ASSERT(key != nullptr, "a field key must not be a null pointer");
        return key != nullptr ? std::string_view(key) : std::string_view("null");
    }
    else
    {
        return std::string_view(key);
    }
}

/** @brief Appends an integer in decimal. */
template <typename Buffer, typename T>
void append_int(Buffer &out, T value)
{
    static_assert(std::is_integral_v<T>, "append_int: expected an integer");
    std::array<char, 24> digits{}; // enough for the 20 digits and the sign of any 64-bit integer
    using widest = std::conditional_t<std::is_signed_v<T>, long long, unsigned long long>;
    const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), static_cast<widest>(value));
    append(out, std::string_view{digits.data(), static_cast<std::size_t>(result.ptr - digits.data())});
}

/** @brief Views spdlog's string view type as a std::string_view. */
template <typename View>
std::string_view view(const View &v) noexcept
{
    return std::string_view{v.data(), v.size()};
}

/** @brief The level of a message, whose member is named differently in spdlog v1 and v2. */
inline level msg_level(const spdlog::details::log_msg &msg) noexcept
{
#if JSPDLOG_SPDLOG_V2
    return msg.log_level;
#else
    return msg.level;
#endif
}

/** @brief The name of a level as spdlog spells it, including names customized with SPDLOG_LEVEL_NAMES. */
inline std::string_view level_name(level lvl) noexcept
{
#if JSPDLOG_SPDLOG_V2
    return spdlog::to_string_view(lvl);
#else
    return view(spdlog::level::to_string_view(lvl));
#endif
}

/** @brief The value of a lowercase hexadecimal digit, or -1 for any other character. */
inline int hex_digit_value(char c) noexcept
{
    static constexpr int FIRST_LETTER_VALUE = 10;
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + FIRST_LETTER_VALUE;
    }
    return -1;
}

/** @brief Size of the token that starts every payload written by a json_logger. */
inline constexpr std::size_t TOKEN_SIZE = 32;
/** @brief Number of hexadecimal digits that give each size in a payload. */
inline constexpr std::size_t SIZE_DIGITS = 8;
/** @brief The number of sizes in a payload. */
inline constexpr std::size_t SIZE_COUNT = 2;
/**
 * @brief The size of the payload before the fields. That is the token, the version byte, and two sizes of SIZE_DIGITS
 * lowercase hexadecimal digits each.
 *
 * The sizes are the size of the fields and the size of the exception section. The fields follow, each entry starting
 * with a comma. Then comes the exception section, and then the message as a quoted JSON string, or nothing for a line
 * without a message.
 *
 * The exception section is empty for a line without the exception of a call. It is null for a std::exception_ptr that
 * holds nothing. Otherwise it holds the exception and its causes, outermost first, as two to four JSON values each. The
 * first is the type as a string. The second is the message as a string, or null where there is none, such as for
 * something that is not a std::exception. After a message that is a string there can be the code as an integer without
 * a plus sign, leading zeros or a negative zero, and then the category as a string. They come together or not at all,
 * and only for a std::error_code or a std::system_error. An integer starts with a digit or a minus sign, and every
 * other value with a quote, so the reader always knows what comes next. The section holds at most MAX_EXCEPTION_DEPTH
 * causes after the exception, and as a whole it is not JSON.
 */
inline constexpr std::size_t PAYLOAD_HEADER_SIZE = TOKEN_SIZE + 1 + (SIZE_COUNT * SIZE_DIGITS);
/**
 * @brief The byte after the token, which names the layout of the payload. Change it whenever the layout changes.
 *
 * A payload from another jspdlog version usually has another token, which a debug build reports. Two versions can share
 * one token, because process_token is not in a namespace that changes with the version. This byte then makes a payload
 * of the other version foreign, so it is escaped into the message and not reported.
 */
inline constexpr char PAYLOAD_VERSION = '3';
/** @brief Largest size that a payload can hold for its fields or its exception section. */
inline constexpr std::size_t MAX_FIELDS_SIZE = 0xffffffffU;
/** @brief How many nested causes of an exception are written at most. Deeper ones are left out. */
inline constexpr int MAX_EXCEPTION_DEPTH = 8;

/** @brief The token that marks a payload as written by a json_logger. */
using payload_token = std::array<char, TOKEN_SIZE>;

/** @brief The start of every token. */
inline constexpr std::string_view TOKEN_PREFIX = "jspdlog:";
/** @brief The characters of the random part of a token, 64 of them, so six random bits choose one. */
inline constexpr std::string_view TOKEN_ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

/** @brief Whether the text has the form of a token, whichever copy of this header made it. */
inline bool has_token_form(std::string_view text) noexcept
{
    return text.size() == TOKEN_SIZE && text.substr(0, TOKEN_PREFIX.size()) == TOKEN_PREFIX &&
           text.find_first_not_of(TOKEN_ALPHABET, TOKEN_PREFIX.size()) == std::string_view::npos;
}

/**
 * @brief Returns the token shared by every json_logger and json_formatter of one copy of this header.
 *
 * There is one copy for the program. Where the platform does not merge them, the executable and each shared library
 * have their own copy.
 *
 * It is random per run and never changes after the first call. A message from outside jspdlog can only be mistaken for
 * a payload if it starts with the token.
 */
inline const payload_token &process_token()
{
    static const payload_token TOKEN = [] {
        static constexpr unsigned ALPHABET_MASK = 63U;
        static_assert(TOKEN_ALPHABET.size() == ALPHABET_MASK + 1);
        static constexpr std::size_t RANDOM_WORDS = 8;
        std::array<std::uint32_t, RANDOM_WORDS + 2> seed{};
        try
        {
            std::random_device rd;
            for (std::size_t i = 0; i < RANDOM_WORDS; ++i)
            {
                seed[i] = rd();
            }
        }
        catch (...) // NOLINT(bugprone-empty-catch): no entropy source, the values below still make the token unique
        {
        }
        // Mixed in so that the token differs per run even when random_device is deterministic.
        const int local = 0;
        seed[RANDOM_WORDS] = static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count());
        seed[RANDOM_WORDS + 1] = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&local));
        std::seed_seq seq(seed.begin(), seed.end());
        std::mt19937_64 gen(seq);
        payload_token t{};
        std::memcpy(t.data(), TOKEN_PREFIX.data(), TOKEN_PREFIX.size());
        for (std::size_t i = TOKEN_PREFIX.size(); i < TOKEN_SIZE; ++i)
        {
            t[i] = TOKEN_ALPHABET[gen() & ALPHABET_MASK];
        }
        return t;
    }();
    return TOKEN;
}

/**
 * @brief Returns the id of the current process, as written under json_options::process_key.
 *
 * On POSIX systems getpid is a system call, which would cost more than the rest of a short line, so the id is read once
 * and cached. A handler registered with pthread_atfork clears the cache in the child after fork, so a forked child
 * writes its own id. A child created without the fork function of the C library, for example by a raw clone system
 * call, would keep the parent's id. If the handler cannot be registered, the id is read on every call. The handler
 * belongs to the shared object that registered it. glibc removes it when dlclose unloads that object, so a later fork
 * does not call into it. macOS keeps such a handler after dlclose, and a fork would then call unmapped code, so there
 * the id is read on every call. On Windows the call is cheap and is not cached.
 */
inline std::size_t process_id() noexcept
{
#if defined(_WIN32) || defined(__APPLE__)
    return static_cast<std::size_t>(spdlog::details::os::pid());
#else
    static std::atomic<std::size_t> cached{0};
    static const bool CACHEABLE =
        ::pthread_atfork(nullptr, nullptr, [] { cached.store(0, std::memory_order_relaxed); }) == 0;
    if (!CACHEABLE)
    {
        return static_cast<std::size_t>(spdlog::details::os::pid());
    }
    std::size_t pid = cached.load(std::memory_order_relaxed);
    if (pid == 0)
    {
        pid = static_cast<std::size_t>(spdlog::details::os::pid());
        cached.store(pid, std::memory_order_relaxed);
    }
    return pid;
#endif
}

/** @brief One top-level field of serialized fields. */
struct field_entry
{
    /** @brief The whole entry, from its comma to the end of its value. */
    std::string_view text;
    /** @brief The quoted key, including the quotes. */
    std::string_view key;
};

/** @brief The offset of the first byte at or after at that is not JSON white space, or the size of the text. */
inline std::size_t skip_space(std::string_view text, std::size_t at) noexcept
{
    const std::size_t found = text.find_first_not_of(" \t\n\r", at);
    return found != std::string_view::npos ? found : text.size();
}

/** @brief The offset just past the string whose opening quote is at at, or npos when it is not closed. */
inline std::size_t skip_string(std::string_view text, std::size_t at) noexcept
{
    for (std::size_t i = at + 1; i < text.size(); ++i)
    {
        if (text[i] == '\\')
        {
            ++i;
        }
        else if (text[i] == '"')
        {
            return i + 1;
        }
    }
    return std::string_view::npos;
}

/**
 * @brief The longest start of a quoted JSON string that takes at most limit bytes once a closing quote is added.
 *
 * It never splits an escape sequence or a UTF-8 sequence. It includes the opening quote and not the closing one.
 * jspdlog escaped the string, so it is valid UTF-8 and every backslash starts an escape. limit is at least 2.
 */
inline std::string_view json_string_prefix(std::string_view quoted, std::size_t limit) noexcept
{
    static constexpr std::size_t UNICODE_ESCAPE_SIZE = 6; // a backslash, u and four hex digits
    static constexpr unsigned TWO_BYTE_LEAD = 0xC0U;
    static constexpr unsigned THREE_BYTE_LEAD = 0xE0U;
    static constexpr unsigned FOUR_BYTE_LEAD = 0xF0U;
    const std::size_t end = quoted.size() - 1; // the closing quote
    if (quoted.size() <= limit)
    {
        return quoted.substr(0, end);
    }
    // The string is longer than limit, so the loop stops before the closing quote, and at + 1 is always in it.
    std::size_t at = 1;
    for (;;)
    {
        const unsigned c = static_cast<unsigned char>(quoted[at]);
        std::size_t step = 1;
        if (c == '\\')
        {
            step = quoted[at + 1] == 'u' ? UNICODE_ESCAPE_SIZE : 2;
        }
        else if (c >= FOUR_BYTE_LEAD)
        {
            step = 4;
        }
        else if (c >= THREE_BYTE_LEAD)
        {
            step = 3;
        }
        else if (c >= TWO_BYTE_LEAD)
        {
            step = 2;
        }
        if (at + step + 1 > limit)
        {
            break;
        }
        at += step;
    }
    return quoted.substr(0, at);
}

/**
 * @brief The offset just past the JSON value that starts at at, including any white space around it, which raw JSON can
 * have. Returns npos if there is no value or it is not closed.
 *
 * It skips strings and nesting by looking at quotes and brackets only. It is not a validator, and it never reads past
 * the end of the text.
 */
inline std::size_t skip_value(std::string_view text, std::size_t at) noexcept
{
    at = skip_space(text, at);
    if (at >= text.size())
    {
        return std::string_view::npos;
    }
    if (text[at] == '"')
    {
        const std::size_t end = skip_string(text, at);
        return end != std::string_view::npos ? skip_space(text, end) : end;
    }
    if (text[at] != '{' && text[at] != '[')
    {
        // A number or a literal ends where the next entry or the enclosing container goes on.
        const std::size_t end = (std::min)(text.find_first_of(",}]", at), text.size());
        return end != at ? end : std::string_view::npos;
    }
    std::size_t depth = 0;
    for (std::size_t i = at; i < text.size(); ++i)
    {
        const char c = text[i];
        if (c == '"')
        {
            const std::size_t end = skip_string(text, i);
            if (end == std::string_view::npos)
            {
                return end;
            }
            i = end - 1;
        }
        else if (c == '{' || c == '[')
        {
            ++depth;
        }
        else if ((c == '}' || c == ']') && --depth == 0)
        {
            return skip_space(text, i + 1);
        }
    }
    return std::string_view::npos;
}

/**
 * @brief Reads the next top-level field of text, which starts with a comma, and removes it from text.
 *
 * Returns false at the end, or if the text is not what jspdlog writes. text is then left as it was, so the caller can
 * tell the two cases apart and copy the rest unchanged.
 */
inline bool next_field(std::string_view &text, field_entry &out) noexcept
{
    if (text.size() < 2 || text[0] != ',')
    {
        return false;
    }
    if (text[1] != '"')
    {
        return false;
    }
    const std::size_t key_end = skip_string(text, 1);
    if (key_end == std::string_view::npos || key_end >= text.size() || text[key_end] != ':')
    {
        return false;
    }
    const std::size_t end = skip_value(text, key_end + 1);
    if (end == std::string_view::npos || (end < text.size() && text[end] != ','))
    {
        return false;
    }
    out.text = text.substr(0, end);
    out.key = text.substr(1, key_end - 1);
    text.remove_prefix(end);
    return true;
}

/**
 * @brief Takes the next value of an exception section, which is a string or null, from the front of section. Returns an
 * empty view if section starts with neither.
 */
inline std::string_view take_section_value(std::string_view &section) noexcept
{
    static constexpr std::string_view NULL_VALUE = "null";
    std::size_t end = 0;
    if (!section.empty() && section.front() == '"')
    {
        end = skip_string(section, 0);
    }
    else if (section.substr(0, NULL_VALUE.size()) == NULL_VALUE)
    {
        end = NULL_VALUE.size();
    }
    if (end == 0 || end == std::string_view::npos)
    {
        return {};
    }
    const std::string_view value = section.substr(0, end);
    section.remove_prefix(end);
    return value;
}

/**
 * @brief Takes the code of an exception from the front of section, if section starts with a digit or a minus sign.
 *
 * The code is a decimal integer that fits an int, without a plus sign, leading zeros or a negative zero. The code is
 * empty if section starts with something else, and then section is unchanged. Returns false if section starts like a
 * code but is not a valid one.
 */
inline bool take_section_code(std::string_view &section, std::string_view &code) noexcept
{
    code = {};
    const auto is_digit = [](char c) { return c >= '0' && c <= '9'; };
    if (section.empty() || (section.front() != '-' && !is_digit(section.front())))
    {
        return true;
    }
    const std::size_t digits_at = section.front() == '-' ? 1 : 0;
    std::size_t end = digits_at;
    while (end < section.size() && is_digit(section[end]))
    {
        ++end;
    }
    const std::size_t count = end - digits_at;
    if (count == 0 || (section[digits_at] == '0' && (count > 1 || digits_at == 1)))
    {
        return false;
    }
    int value = 0;
    const char *const first = section.data();
    const auto result = std::from_chars(first, first + end, value);
    if (result.ec != std::errc{} || result.ptr != first + end)
    {
        return false;
    }
    code = section.substr(0, end);
    section.remove_prefix(end);
    return true;
}

/** @brief One exception of a section, as views into it. The values are JSON text, strings with their quotes. */
struct section_exception
{
    /** @brief The quoted type. */
    std::string_view type;
    /** @brief The quoted message, or null. */
    std::string_view message;
    /** @brief The code, or empty if there is none. */
    std::string_view code;
    /** @brief The quoted category, or empty if there is no code. */
    std::string_view category;
};

/** @brief Takes the next exception from the front of section. Returns false if section does not start with one. */
inline bool take_section_exception(std::string_view &section, section_exception &out) noexcept
{
    out = {};
    out.type = take_section_value(section);
    if (out.type.empty() || out.type.front() != '"')
    {
        return false;
    }
    out.message = take_section_value(section);
    if (out.message.empty())
    {
        return false;
    }
    if (out.message.front() != '"')
    {
        return true; // null, which never has a code
    }
    if (!take_section_code(section, out.code))
    {
        return false;
    }
    if (!out.code.empty())
    {
        out.category = take_section_value(section);
        return !out.category.empty() && out.category.front() == '"';
    }
    return true;
}

/** @brief Whether the text is an exception section of a payload, as PAYLOAD_HEADER_SIZE describes it. */
inline bool is_exception_section(std::string_view section) noexcept
{
    if (section.empty() || section == "null")
    {
        return true;
    }
    section_exception exception;
    for (int pair = 0; pair <= MAX_EXCEPTION_DEPTH; ++pair)
    {
        if (!take_section_exception(section, exception))
        {
            return false;
        }
        if (section.empty())
        {
            return true;
        }
    }
    return false;
}

/** @brief What the formatter found in a payload. */
struct parsed_payload
{
    /** @brief Whether the payload was written by a json_logger with the expected token. */
    bool ours = false;
    /**
     * @brief Whether only the token makes the payload foreign. Then a json_logger of another copy of this header wrote
     * it.
     *
     * The token has the right form, and so does every other part of the protocol, which ordinary text practically never
     * matches. The other members are empty then.
     */
    bool other_token = false;
    /**
     * @brief Whether the token and the sizes have the right form, but the version byte differs. Then a json_logger of
     * another jspdlog version wrote it.
     *
     * The other members are empty then.
     */
    bool other_version = false;
    /** @brief The fields, each entry starting with a comma. May be empty. */
    std::string_view fields;
    /** @brief The exception section, empty when the line has no exception of a call. */
    std::string_view exception;
    /** @brief The message as a quoted JSON string, or empty when the line has no message. */
    std::string_view message;
};

/**
 * @brief Splits a payload into its parts, or reports that it is not a payload of this process.
 *
 * The token, version, sizes and section boundaries are checked, but the field values are not validated as JSON.
 * Payloads that fail these checks are escaped into the message as foreign text.
 */
inline parsed_payload parse_payload(std::string_view p, const payload_token &token) noexcept
{
    if (p.size() < PAYLOAD_HEADER_SIZE)
    {
        return {};
    }
    const bool own = std::memcmp(p.data(), token.data(), TOKEN_SIZE) == 0;
    if (!own && !has_token_form(p.substr(0, TOKEN_SIZE)))
    {
        return {};
    }
    static constexpr unsigned NIBBLE_BITS = 4U;
    std::array<std::size_t, SIZE_COUNT> sizes{};
    for (std::size_t i = 0; i < SIZE_COUNT * SIZE_DIGITS; ++i)
    {
        const int d = hex_digit_value(p[TOKEN_SIZE + 1 + i]);
        if (d < 0)
        {
            return {};
        }
        std::size_t &size = sizes[i / SIZE_DIGITS];
        size = (size << NIBBLE_BITS) | static_cast<std::size_t>(d);
    }
    if (p[TOKEN_SIZE] != PAYLOAD_VERSION)
    {
        // Our own token with another version byte is damaged or forged text, or a payload of another version that
        // shares the token. It is foreign either way, and not reported.
        parsed_payload other;
        other.other_version = !own;
        return other;
    }
    const auto [fields_size, exception_size] = sizes;
    const std::string_view rest = p.substr(PAYLOAD_HEADER_SIZE);
    // Compared one at a time, so that two large sizes cannot overflow.
    if (fields_size > rest.size() || exception_size > rest.size() - fields_size)
    {
        return {};
    }
    const std::string_view fields = rest.substr(0, fields_size);
    const std::string_view exception = rest.substr(fields_size, exception_size);
    const std::string_view message = rest.substr(fields_size + exception_size);
    const bool fields_ok = fields.empty() || fields.front() == ',';
    const bool message_ok = message.empty() || (message.size() >= 2 && message.front() == '"' && message.back() == '"');
    if (!fields_ok || !message_ok || !is_exception_section(exception))
    {
        return {};
    }
    if (!own)
    {
        parsed_payload other;
        other.other_token = true;
        return other;
    }
    parsed_payload result;
    result.ours = true;
    result.fields = fields;
    result.exception = exception;
    result.message = message;
    return result;
}

/**
 * @brief Returns the first top-level key of the fields that appears twice, is one of the reserved keys, or is the
 * exception key. It is empty when there is none.
 *
 * The exception key is the error key for a line with the exception of an exception call, and empty otherwise. All keys
 * are quoted like those of the text, also the result. It compares every key with every earlier one, which is quadratic
 * in the number of fields.
 */
inline std::string_view find_duplicate_key(
    std::string_view fields, const std::vector<std::string> &reserved, std::string_view exception_key
) noexcept
{
    std::string_view rest = fields;
    field_entry entry;
    while (next_field(rest, entry))
    {
        if (entry.key == exception_key || std::find(reserved.begin(), reserved.end(), entry.key) != reserved.end())
        {
            return entry.key;
        }
        std::string_view earlier = fields.substr(0, static_cast<std::size_t>(entry.text.data() - fields.data()));
        field_entry other;
        while (next_field(earlier, other))
        {
            if (other.key == entry.key)
            {
                return entry.key;
            }
        }
    }
    return {};
}

/** @brief Throws std::length_error when a part of this size does not fit the 4 GiB of the payload protocol. */
inline void check_fields_size(std::size_t size)
{
    if (size > MAX_FIELDS_SIZE)
    {
        throw std::length_error("jspdlog: fields or an exception larger than 4 GiB");
    }
}

/**
 * @brief Writes a size into the placeholder that holds it in a payload.
 *
 * Throws std::length_error when the size does not fit its fixed width.
 */
inline void patch_hex_size(spdlog::memory_buf_t &out, std::size_t at, std::size_t size)
{
    static constexpr unsigned NIBBLE_BITS = 4U;
    static constexpr unsigned NIBBLE_MASK = 0xFU;
    check_fields_size(size);
    for (std::size_t i = 0; i < SIZE_DIGITS; ++i)
    {
        const unsigned shift = NIBBLE_BITS * static_cast<unsigned>(SIZE_DIGITS - 1 - i);
        out.data()[at + i] = HEX_DIGITS[(size >> shift) & NIBBLE_MASK];
    }
}

/**
 * @brief Appends the start of a payload. That is the token, the version byte, the sizes, the fields from write_fields
 * and the exception section from write_exception.
 *
 * The caller then appends the message. json_logger and the error handler both use it, so they write the same protocol.
 */
template <typename WriteFields, typename WriteException>
void write_payload(
    spdlog::memory_buf_t &out,
    const payload_token &token,
    const WriteFields &write_fields,
    const WriteException &write_exception
)
{
    append(out, std::string_view{token.data(), token.size()});
    out.push_back(PAYLOAD_VERSION);
    const std::size_t sizes_at = out.size();
    for (std::size_t i = 0; i < SIZE_COUNT; ++i)
    {
        append(out, std::string_view{"00000000", SIZE_DIGITS});
    }
    const std::size_t fields_at = out.size();
    write_fields(out);
    const std::size_t fields_end = out.size();
    write_exception(out);
    patch_hex_size(out, sizes_at, fields_end - fields_at);
    patch_hex_size(out, sizes_at + SIZE_DIGITS, out.size() - fields_end);
}

/**
 * @brief Hands spdlog the function that writes a line's fields and message.
 *
 * Logged with the format string "{}", the function runs while spdlog formats the line, inside spdlog's error handling.
 * json_logger writes the payload itself and passes it to spdlog as a finished message. It logs a deferred_payload of a
 * finished_payload only where that would leave an error outside spdlog's error handling. That is when writing the
 * payload threw, and with the spdlog v1 backtrace, which spdlog does not guard for a finished message.
 */
template <typename Write>
struct deferred_payload
{
    /** @brief Appends the fields and message to a buffer. */
    const Write *write;
};

/**
 * @brief A write function for deferred_payload that appends a finished payload, or rethrows what writing it threw, so
 * that the logger's error handler sees the failure as if spdlog had formatted the line.
 */
class finished_payload
{
public:
    /** @brief Holds the payload, which must outlive this, and the exception of writing it, or null. */
    finished_payload(std::string_view payload, std::exception_ptr error) noexcept
        : payload_(payload), error_(std::move(error))
    {
    }

    /** @brief Rethrows the exception if there is one, and otherwise appends the payload. */
    void operator()(spdlog::memory_buf_t &out) const
    {
        if (error_)
        {
            std::rethrow_exception(error_);
        }
        append(out, payload_);
    }

private:
    /** @brief The finished payload, empty when writing it threw. */
    std::string_view payload_;
    /** @brief The exception that writing the payload threw, or null. */
    std::exception_ptr error_;
};

} // namespace detail
} // namespace jspdlog

#if JSPDLOG_DETAIL_STD_FORMAT
/** @brief Formats a jspdlog::detail::deferred_payload by running its write function. */
template <typename Write>
struct std::formatter<jspdlog::detail::deferred_payload<Write>, char>
{
    /** @brief Accepts only an empty format specification. */
    constexpr auto parse(std::format_parse_context &ctx) -> decltype(ctx.begin()) { return ctx.begin(); }
#else
/** @brief Formats a jspdlog::detail::deferred_payload by running its write function. */
template <typename Write>
struct fmt::formatter<jspdlog::detail::deferred_payload<Write>>
{
    /** @brief Accepts only an empty format specification. */
    constexpr auto parse(fmt::format_parse_context &ctx) -> decltype(ctx.begin()) { return ctx.begin(); }
#endif

    /** @brief Runs the write function and copies its output, in bulk where the library's output allows it. */
    template <typename Context>
    auto format(const jspdlog::detail::deferred_payload<Write> &payload, Context &ctx) const -> decltype(ctx.out())
    {
        spdlog::memory_buf_t buf;
        (*payload.write)(buf);
        return spdlog::fmt_lib::format_to(ctx.out(), "{}", spdlog::fmt_lib::string_view{buf.data(), buf.size()});
    }
};

namespace jspdlog
{

class json_logger;
class located_logger;

namespace detail
{

struct logger_access;

/**
 * @brief Year, month and day of a count of days since 1970-01-01, proleptic Gregorian.
 *
 * This is Howard Hinnant's civil_from_days. It needs no time zone database and no gmtime, so it is thread-safe and
 * works for any year. The constants are those of the published algorithm.
 */
// NOLINTBEGIN(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)
constexpr void civil_from_days(long long z, long long &y, unsigned &m, unsigned &d) noexcept
{
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const auto doe = static_cast<unsigned>(z - (era * 146097));
    const unsigned yoe = (doe - (doe / 1460) + (doe / 36524) - (doe / 146096)) / 365;
    const unsigned doy = doe - ((365 * yoe) + (yoe / 4) - (yoe / 100));
    const unsigned mp = ((5 * doy) + 2) / 153;
    d = doy - (((153 * mp) + 2) / 5) + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = static_cast<long long>(yoe) + (era * 400) + (m <= 2 ? 1 : 0);
}
// NOLINTEND(cppcoreguidelines-avoid-magic-numbers,readability-magic-numbers)

/** @brief Local time of a second, false when the C library cannot convert it. */
inline bool local_time(std::time_t t, std::tm &out) noexcept
{
#ifdef _WIN32
    return ::localtime_s(&out, &t) == 0;
#else
    return ::localtime_r(&t, &out) != nullptr;
#endif
}

/** @brief The parts of the RFC 3339 timestamp of one second. */
struct broken_down
{
    /** @brief The year, 0 to 9999 when RFC 3339 can write it. */
    long long year = 0;
    /** @brief The month, from 1. */
    unsigned month = 0;
    /** @brief The day of the month, from 1. */
    unsigned day = 0;
    /** @brief The hour, 0 to 23. */
    unsigned hour = 0;
    /** @brief The minute, 0 to 59. */
    unsigned minute = 0;
    /** @brief The second, 0 to 59, or 60 for a leap second of the local time zone. */
    unsigned second = 0;
    /** @brief Minutes east of UTC, zero in UTC. */
    int offset_minutes = 0;
    /** @brief Whether the parts are in UTC, asked for or because local time was not available. */
    bool utc = true;
};

/**
 * @brief Fills out for a second since the Unix epoch, in local time or UTC. Returns false if the year is outside 0000
 * to 9999, which RFC 3339 cannot write.
 *
 * UTC is computed here and cannot fail. A second that the C library cannot give in local time is given in UTC, so the
 * result still says when it was, and utc says in which zone.
 */
inline bool break_down(long long second, bool local, broken_down &out)
{
    static constexpr long long SECONDS_PER_MINUTE = 60;
    static constexpr long long MINUTES_PER_HOUR = 60;
    static constexpr long long SECONDS_PER_HOUR = SECONDS_PER_MINUTE * MINUTES_PER_HOUR;
    static constexpr long long SECONDS_PER_DAY = SECONDS_PER_HOUR * 24;
    static constexpr long long TM_YEAR_BASE = 1900;
    static constexpr long long LAST_YEAR = 9999;
    std::tm tm{};
    const auto t = static_cast<std::time_t>(second);
    // The comparison fails for a second that does not fit a narrow time_t.
    if (local && static_cast<long long>(t) == second && local_time(t, tm))
    {
        out.year = tm.tm_year + TM_YEAR_BASE;
        out.month = static_cast<unsigned>(tm.tm_mon + 1);
        out.day = static_cast<unsigned>(tm.tm_mday);
        out.hour = static_cast<unsigned>(tm.tm_hour);
        out.minute = static_cast<unsigned>(tm.tm_min);
        out.second = static_cast<unsigned>(tm.tm_sec);
        out.offset_minutes = spdlog::details::os::utc_minutes_offset(tm);
        out.utc = false;
    }
    else
    {
        long long days = second / SECONDS_PER_DAY;
        long long in_day = second % SECONDS_PER_DAY;
        if (in_day < 0)
        {
            in_day += SECONDS_PER_DAY;
            --days;
        }
        civil_from_days(days, out.year, out.month, out.day);
        out.hour = static_cast<unsigned>(in_day / SECONDS_PER_HOUR);
        out.minute = static_cast<unsigned>((in_day / SECONDS_PER_MINUTE) % MINUTES_PER_HOUR);
        out.second = static_cast<unsigned>(in_day % SECONDS_PER_MINUTE);
        out.offset_minutes = 0;
        out.utc = true;
    }
    return out.year >= 0 && out.year <= LAST_YEAR;
}

/** @brief Appends a number of 0 or more as exactly digits decimal digits, with leading zeros. */
template <typename Buffer>
void append_digits(Buffer &out, long long value, int digits)
{
    static constexpr long long BASE = 10;
    std::array<char, std::numeric_limits<long long>::digits10 + 1> text{};
    for (int i = digits; i > 0; --i)
    {
        text[static_cast<std::size_t>(i - 1)] = static_cast<char>('0' + (value % BASE));
        value /= BASE;
    }
    append(out, std::string_view{text.data(), static_cast<std::size_t>(digits)});
}

/** @brief Appends the date and time of parts as RFC 3339 writes them, such as 2026-11-23T08:00:00. */
template <typename Buffer>
void append_date_time(Buffer &out, const broken_down &parts)
{
    append_digits(out, parts.year, 4);
    out.push_back('-');
    append_digits(out, parts.month, 2);
    out.push_back('-');
    append_digits(out, parts.day, 2);
    out.push_back('T');
    append_digits(out, parts.hour, 2);
    out.push_back(':');
    append_digits(out, parts.minute, 2);
    out.push_back(':');
    append_digits(out, parts.second, 2);
}

} // namespace detail

class fields;

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
struct writer_access;
} // namespace detail

/**
 * @brief Specialize to give a type you do not own a JSON form. The primary template has no write member.
 *
 * Use it for types from other libraries or the standard library, and for enums, because it needs no function that
 * argument-dependent lookup finds. For your own types, a jspdlog_serialize function next to the type is shorter. The
 * second parameter lets one specialization cover a family of types.
 *
 * Declare the specialization in a header that every source file includes before it logs the type, best next to the type
 * itself. If one source file logs the type without seeing the specialization, the program breaks the one definition
 * rule, and the compiler does not warn. The value is then written in another form, such as a number or a name. The same
 * holds for jspdlog_serialize and format_as.
 *
 * @code
 * template <>
 * struct jspdlog::serializer<QString>
 * {
 *     static void write(jspdlog::json_writer &w, const QString &s) { w.value(s.toStdString()); }
 * };
 * @endcode
 */
template <typename T, typename Enable = void>
struct serializer
{
};

/**
 * @brief Writes JSON values into spdlog's memory buffer. fields uses it for every value, and your serializers receive
 * it.
 *
 * value writes anything that has a JSON form:
 *
 * - bool, integers, floating-point numbers (NaN and infinity are null), nullptr and a null C string (null), std::string
 *   and anything that converts to std::string_view, char (a one-character string), raw_json and fields.
 * - What redacted and masked return: a string that hides all or most of a sensitive value.
 * - What as_hex and as_base64 return: the bytes as a string, instead of an array of numbers.
 * - std::filesystem::path: the UTF-8 string that u8string gives.
 * - std::optional (the value, or null when empty), std::nullopt and std::monostate (null), and std::variant (the
 *   active alternative, null when valueless).
 * - Enums: the name when {fmt} has a formatter for the enum (a fmt::formatter specialization, or format_as in {fmt} 10
 *   and newer, which may also return a number), otherwise the number.
 * - std::chrono::duration: milliseconds. A duration with an integer representation and a period that is a whole number
 *   of milliseconds is written as an integer, any other duration as a floating-point number, so the JSON type depends
 *   on the C++ type only. Put the unit in the key, for example elapsed_ms.
 * - std::chrono::system_clock time points of any duration: an RFC 3339 UTC string with milliseconds, such as
 *   2026-11-23T08:00:00.123Z. Years outside 0000 to 9999 are written as null. Other clocks are rejected.
 * - Ranges (std::vector, std::array, std::list, std::set, std::span, C arrays and anything with begin and end): arrays.
 * - Maps whose key converts to std::string_view: objects, in the iteration order of the map. A std::multimap can write
 *   a key twice.
 * - std::pair and std::tuple, and maps with other keys (as an array of [key, value] pairs): arrays.
 * - Exceptions (anything derived from std::exception), std::exception_ptr and std::error_code: an object with the type
 *   name under type, the message under message and the nested causes as a chain under cause. A std::error_code, and a
 *   std::system_error found through RTTI, also have the code under code and the name of its category under category. A
 *   null std::exception_ptr is null. The json_options of a sink name the members of the exception passed first to a
 *   logging call, not those of a value.
 * - Your own types, through jspdlog_serialize or serializer. They win over the exception form.
 *
 * Everything is recursive, so a std::map of std::optional of std::vector of your own type works. Wide characters,
 * pointers other than C strings and types without a JSON form are rejected at compile time.
 *
 * Commas are inserted automatically. Inside an object, call key before each value. Inside an array, call value for each
 * element. A serializer must write exactly one value. Like raw_json, the writer does not validate the structure in
 * release builds. Debug builds check what is cheap to check through JSPDLOG_ASSERT.
 *
 * @code
 * namespace shop
 * {
 * inline void jspdlog_serialize(jspdlog::json_writer &w, const money &m)
 * {
 *     w.begin_object();
 *     w.member("cents", m.cents);
 *     w.member("currency", m.currency);
 *     w.end_object();
 * }
 * } // namespace shop
 * @endcode
 */
class json_writer
{
public:
    /** @brief Creates a writer that appends to out. The buffer must outlive the writer. */
    explicit json_writer(spdlog::memory_buf_t &out) noexcept
        : out_(&out)
    {
    }

    /** @brief Writes any supported value, including containers and types with a serializer. */
    template <typename T>
    void value(const T &v);

    /**
     * @brief How many objects and arrays can be open at once. begin_object and begin_array throw std::length_error past
     * it, so a deeper value fails like any value whose serializer throws. Containers count too. raw JSON does not.
     */
    static constexpr int MAX_DEPTH = 256;

    /**
     * @brief Writes pre-serialized JSON as one value, or null when it is empty or holds only white space. Each CR and
     * LF becomes a space, so pretty-printed JSON keeps the log line whole. In valid JSON they appear only between
     * tokens, so the value is the same.
     */
    void raw(std::string_view json)
    {
        if (json.find_first_not_of(" \t\r\n") == std::string_view::npos)
        {
            scalar_("null");
            return;
        }
        auto line_break = json.find_first_of("\r\n");
        if (line_break == std::string_view::npos)
        {
            scalar_(json);
            return;
        }
        separate_();
        while (line_break != std::string_view::npos)
        {
            detail::append(*out_, json.substr(0, line_break));
            out_->push_back(' ');
            json.remove_prefix(line_break + 1);
            line_break = json.find_first_of("\r\n");
        }
        detail::append(*out_, json);
        done_();
    }

    /** @brief Opens an object. Call key and value alternately, then end_object. */
    void begin_object() { open_('{'); }
    /** @brief Writes a key inside an object. The next call must write its value. */
    void key(std::string_view k)
    {
        JSPDLOG_ASSERT(depth_ > 0 && !after_key_, "jspdlog: key outside a container, or two keys in a row");
        JSPDLOG_ASSERT(depth_ == 0 || innermost_is_object_(), "jspdlog: key inside an array");
        separate_(true);
        detail::append_json_quoted(*out_, k);
        out_->push_back(':');
        after_key_ = true;
    }
    /** @brief Writes a char array key, which ends at its first null character or at its end. */
    template <std::size_t N>
    void key(const char (&k)[N])
    {
        key(detail::char_array_view(k));
    }
    /** @brief Closes the innermost object. */
    void end_object()
    {
        JSPDLOG_ASSERT(depth_ == 0 || innermost_is_object_(), "jspdlog: end_object closes an array");
        close_('}');
    }
    /** @brief Opens an array. Call value for each element, then end_array. */
    void begin_array() { open_('['); }
    /** @brief Closes the innermost array. */
    void end_array()
    {
        JSPDLOG_ASSERT(depth_ == 0 || !innermost_is_object_(), "jspdlog: end_array closes an object");
        close_(']');
    }

    /** @brief Writes key(k) followed by value(v). */
    template <typename T>
    void member(std::string_view k, const T &v)
    {
        key(k);
        value(v);
    }

    /** @brief Writes key(k) followed by value(v) for a char array key, which ends at its first null character. */
    template <std::size_t N, typename T>
    void member(const char (&k)[N], const T &v)
    {
        key(k);
        value(v);
    }

private:
    friend struct detail::writer_access;
    friend class fields;

    /** @brief Whether the innermost open container is an object. Call only when depth_ is above zero. */
    [[nodiscard]] bool innermost_is_object_() const noexcept
    {
        const auto index = static_cast<std::size_t>(depth_ - 1);
        return ((object_bits_[index / WORD_BITS] >> (index % WORD_BITS)) & 1U) != 0;
    }

    /**
     * @brief Writes a comma when a value precedes this one in the same container. A key passes is_key, every other
     * value must follow a key inside an object.
     */
    void separate_([[maybe_unused]] bool is_key = false)
    {
        JSPDLOG_ASSERT(!need_comma_ || depth_ > 0, "jspdlog: a serializer wrote more than one value");
        JSPDLOG_ASSERT(
            is_key || depth_ == 0 || after_key_ || !innermost_is_object_(),
            "jspdlog: a value without a key in an object"
        );
        if (need_comma_)
        {
            out_->push_back(',');
        }
        need_comma_ = false;
    }

    /** @brief Marks that a value was completed. */
    void done_() noexcept
    {
        need_comma_ = true;
        after_key_ = false;
    }

    /** @brief Writes text that is already valid JSON as one value. */
    void scalar_(std::string_view text)
    {
        separate_();
        detail::append(*out_, text);
        done_();
    }

    /** @brief Writes a quoted, escaped string. */
    void string_(std::string_view text)
    {
        separate_();
        detail::append_json_quoted(*out_, text);
        done_();
    }

    /** @brief Writes an integer in decimal. */
    template <typename T>
    void integer_(T number)
    {
        separate_();
        detail::append_int(*out_, number);
        done_();
    }

    /**
     * @brief Writes a floating-point number. A whole number keeps a trailing .0, so consumers that infer types from the
     * text still see a float. NaN and infinity become null, because JSON has no token for them.
     */
    template <typename T>
    void floating_(T number)
    {
        if (!std::isfinite(number))
        {
            scalar_("null");
            return;
        }
        // On the stack, so writing a number allocates nothing where the buffer has inline storage.
        spdlog::memory_buf_t text;
        spdlog::fmt_lib::format_to(std::back_inserter(text), "{}", number);
        if (detail::view(text).find_first_of(".eE") == std::string_view::npos)
        {
            detail::append(text, ".0");
        }
        scalar_(detail::view(text));
    }

    /** @brief Writes a time in UTC as an RFC 3339 string with milliseconds. The year of parts is 0 to 9999. */
    void utc_time_(const detail::broken_down &parts, long long milliseconds)
    {
        separate_();
        out_->push_back('"');
        detail::append_date_time(*out_, parts);
        out_->push_back('.');
        detail::append_digits(*out_, milliseconds, 3);
        out_->push_back('Z');
        out_->push_back('"');
        done_();
    }

    /** @brief Opens an object or an array. Throws std::length_error past the nesting limit. */
    void open_(char bracket)
    {
        // Values nest by recursion, so without a limit a deeply nested one would overflow the stack.
        if (depth_ >= MAX_DEPTH)
        {
            throw std::length_error("jspdlog: objects and arrays nested too deep");
        }
        separate_();
        out_->push_back(bracket);
        // The depth before the increment is below MAX_DEPTH here, so the bit is in range.
        const auto index = static_cast<std::size_t>(depth_);
        const std::uint64_t mask = std::uint64_t{1} << (index % WORD_BITS);
        std::uint64_t &word = object_bits_[index / WORD_BITS];
        word = bracket == '{' ? (word | mask) : (word & ~mask);
        ++depth_;
        need_comma_ = false;
        after_key_ = false;
    }

    /** @brief Closes an object or an array. */
    void close_(char bracket)
    {
        JSPDLOG_ASSERT(depth_ > 0 && !after_key_, "jspdlog: closing without an open container, or after a key");
        --depth_;
        out_->push_back(bracket);
        done_();
    }

    /** @brief Whether exactly one value was written and nothing is left open. */
    [[nodiscard]] bool complete_() const noexcept { return depth_ == 0 && !after_key_ && need_comma_; }

    /** @brief The buffer written to. */
    spdlog::memory_buf_t *out_;
    /** @brief Whether the next value or key needs a comma before it. */
    bool need_comma_ = false;
    /** @brief The number of open objects and arrays. Stored in every build, so the layout does not depend on NDEBUG. */
    int depth_ = 0;
    /** @brief The bits in one word of object_bits_. */
    static constexpr std::size_t WORD_BITS = 64;
    static_assert(MAX_DEPTH % WORD_BITS == 0, "object_bits_ must hold exactly MAX_DEPTH bits");
    /**
     * @brief One bit per nesting level, set when that level is an object. Stored in every build, like depth_, so the
     * layout does not depend on NDEBUG. Only the debug checks read it.
     */
    std::array<std::uint64_t, MAX_DEPTH / WORD_BITS> object_bits_{};
    /** @brief Whether a key was written and its value is still missing. */
    bool after_key_ = false;
};

/**
 * @brief Typed key/value fields for a log line, serialized when they are set.
 *
 * Pass them per call, usually as a braced list such as {"user_id", 42, "ok", true}, or bind them to a child logger with
 * json_logger::with. Values keep their JSON type, so numbers and booleans stay filterable as such. Fields keep the
 * order in which their keys were first set. Setting a key that exists replaces its value and keeps its position, and
 * update and operator+ do the same for every field of the right-hand side.
 *
 * A key is written exactly as it is given. So it must be valid UTF-8, with no quote, backslash or control character,
 * and the constructor and set throw std::invalid_argument for any other key. Names that come from data belong in a
 * map value, whose keys are escaped. A braced list passed to a logging call escapes such a key instead.
 *
 * Fields are meant to be small. A lookup scans the keys, which is faster than a map for the handful of keys a log line
 * carries. The serialized text of all fields lives in one string, with a separate index. A braced list passed to a
 * logging call is not a fields object. It is serialized only when the line is written.
 *
 * A field with a reserved key of the sink writes that key twice in the line. Examples are the message key, and the
 * error key in a line with the exception of an exception call. A call field whose key is already bound, or that a
 * braced list repeats, does the same. Avoiding that is up to the caller. reserved_keys lists the reserved keys, and
 * json_options::on_duplicate_key finds duplicate keys when a line is written.
 */
class fields
{
public:
    /** @brief Creates an empty set. Add fields with set or update. */
    fields() = default;

    /**
     * @brief Creates fields from alternating keys and values. A key can be anything that converts to std::string_view.
     *
     * Throws std::invalid_argument for a key that escaping would change, as the class describes.
     */
    template <typename K, typename V, typename... Rest>
    fields(K &&key, V &&value, Rest &&...rest)
    {
        static_assert(sizeof...(Rest) % 2 == 0, "fields: expected key/value pairs");
        entries_.reserve((sizeof...(Rest) / 2) + 1);
        text_.reserve(estimate_size_(key, value, rest...));
        insert_pairs_(std::forward<K>(key), std::forward<V>(value), std::forward<Rest>(rest)...);
    }

    /**
     * @brief Sets a key to any value that has a JSON form, as json_writer lists them. A key that exists gets the new
     * value at its old position.
     *
     * The key is copied at once, so it can be a temporary. A type without a JSON form, a wide character and a pointer
     * other than a C string are rejected at compile time. Give your own types a JSON form with jspdlog_serialize or a
     * specialization of serializer.
     *
     * Throws std::invalid_argument for a key that escaping would change, as the class describes, and std::length_error
     * if the fields would exceed 4 GiB. The fields are then unchanged.
     */
    template <typename T>
    void set(std::string_view key, const T &value)
    {
        detail::require_plain_field_key(key);
        put_value_(key, value);
    }

    /**
     * @brief Sets a char array key. The key ends at its first null character or at the end of the array, so a
     * buffer without a null character is not read past its end.
     */
    template <std::size_t N, typename T>
    void set(const char (&key)[N], const T &value)
    {
        set(detail::char_array_view(key), value);
    }

    /**
     * @brief Sets every field of other. Where both have a key, the value from other wins and the key keeps its
     * position.
     */
    void update(const fields &other)
    {
        if (&other == this)
        {
            return;
        }
        for (const entry &e : other.entries_)
        {
            const std::string_view text{other.text_.data() + e.begin, e.size};
            put_text_(other.key_of_(e), text);
        }
    }

    /** @brief Returns lhs updated with rhs. Where both have a key, the value from rhs wins. */
    friend fields operator+(fields lhs, const fields &rhs)
    {
        lhs.update(rhs);
        return lhs;
    }

    /** @brief Whether there are no fields. */
    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
    /** @brief The number of distinct keys. */
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    /** @brief Whether a key is present. A key that set would reject is never present. */
    [[nodiscard]] bool contains(std::string_view key) const noexcept { return index_of_(key) != entries_.size(); }
    /** @brief Whether a char array key is present. It ends at its first null character or at its end. */
    template <std::size_t N>
    [[nodiscard]] bool contains(const char (&key)[N]) const
    {
        return contains(detail::char_array_view(key));
    }
    /** @brief Removes every field. */
    void clear() noexcept
    {
        text_.clear();
        entries_.clear();
    }

    /** @brief Returns the fields as a JSON object in insertion order. An empty set gives {}. */
    [[nodiscard]] std::string to_json() const
    {
        if (text_.empty())
        {
            return "{}";
        }
        std::string out = text_;
        out.front() = '{';
        out.push_back('}');
        return out;
    }

private:
    friend class json_logger;
    friend struct detail::writer_access;

    /** @brief Where one field lies in text_. */
    struct entry
    {
        /** @brief Offset of the comma that starts the field. */
        std::uint32_t begin;
        /** @brief Size of the whole field, from the comma to the end of the value. */
        std::uint32_t size;
        /** @brief Size of the key, without its quotes. It follows the comma and the opening quote. */
        std::uint32_t key_size;
    };

    /** @brief Cuts text_ back to its old size unless released, so a field that fails half-written leaves no trace. */
    class truncate_guard
    {
    public:
        /** @brief Remembers the current size of s. */
        explicit truncate_guard(std::string &s) noexcept
            : s_(&s), size_(s.size())
        {
        }
        truncate_guard(const truncate_guard &) = delete;
        truncate_guard &operator=(const truncate_guard &) = delete;
        /** @brief Cuts the string back unless release was called. */
        ~truncate_guard()
        {
            if (s_ != nullptr)
            {
                s_->resize(size_);
            }
        }
        /** @brief Keeps what was appended. */
        void release() noexcept { s_ = nullptr; }

    private:
        std::string *s_;
        std::size_t size_;
    };

    /** @brief A rough size of the text of the pairs of the variadic constructor, so one allocation usually suffices. */
    template <typename K, typename V, typename... Rest>
    static std::size_t estimate_size_(const K &key, const V & /*value*/, const Rest &...rest) noexcept
    {
        static constexpr std::size_t PUNCTUATION_AND_VALUE = 16; // comma, quotes, colon and a short value
        std::size_t size = PUNCTUATION_AND_VALUE;
        if constexpr (std::is_convertible_v<const K &, std::string_view>)
        {
            size += detail::key_view(key).size();
        }
        if constexpr (sizeof...(Rest) > 0)
        {
            size += estimate_size_(rest...);
        }
        return size;
    }

    template <typename K, typename V, typename... Rest>
    // NOLINTNEXTLINE(cppcoreguidelines-missing-std-forward): the key is only viewed, through whatever it allows
    void insert_pairs_(K &&key, V &&value, Rest &&...rest)
    {
        static_assert(
            std::is_convertible_v<std::decay_t<K>, std::string_view>,
            "fields: key must be convertible to std::string_view"
        );
        const std::string_view text = detail::key_view(key);
        detail::require_plain_field_key(text);
        put_value_(text, std::forward<V>(value));
        if constexpr (sizeof...(Rest) > 0)
        {
            insert_pairs_(std::forward<Rest>(rest)...);
        }
    }

    /** @brief The key of an entry, without its quotes. */
    [[nodiscard]] std::string_view key_of_(const entry &e) const noexcept
    {
        return {text_.data() + e.begin + 2, e.key_size};
    }

    /** @brief The index of the entry with this key, or the number of entries when there is none. */
    [[nodiscard]] std::size_t index_of_(std::string_view key) const noexcept
    {
        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            if (key_of_(entries_[i]) == key)
            {
                return i;
            }
        }
        return entries_.size();
    }

#ifdef _MSC_VER
// A serializer that always throws makes the code after the call unreachable in these functions, which C4702 reports.
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
    /**
     * @brief Writes a comma, the quoted key, a colon and the value to a buffer. The key is plain, so it is copied
     * unscanned.
     */
    template <typename T>
    static void write_field_(spdlog::memory_buf_t &out, std::string_view key, const T &value)
    {
        out.push_back(',');
        out.push_back('"');
        detail::append(out, key);
        out.push_back('"');
        out.push_back(':');
        json_writer w(out);
        w.value(value);
        JSPDLOG_ASSERT(w.complete_(), "jspdlog: a serializer left an object or array open, or wrote no value");
    }

    /** @brief Stores a field from a value under a plain key. A key that exists keeps its position. */
    template <typename T>
    void put_value_(std::string_view key, const T &value)
    {
        // The value is written to a buffer first. It may be this object, whose text must not change while it is read.
        spdlog::memory_buf_t field;
        write_field_(field, key, value);
        put_text_(key, {field.data(), field.size()});
    }
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    /** @brief Stores a field whose text is ready. A key that exists keeps its position. */
    void put_text_(std::string_view key, std::string_view text)
    {
        const std::size_t i = index_of_(key);
        if (i != entries_.size())
        {
            replace_(i, text);
            return;
        }
        truncate_guard guard(text_);
        const std::size_t begin = text_.size();
        text_.append(text.data(), text.size());
        add_entry_(begin, key.size());
        guard.release();
    }

    /** @brief Records the field that starts at begin and ends at the end of text_. */
    void add_entry_(std::size_t begin, std::size_t key_size)
    {
        detail::check_fields_size(text_.size());
        entry e{};
        e.begin = static_cast<std::uint32_t>(begin);
        e.size = static_cast<std::uint32_t>(text_.size() - begin);
        e.key_size = static_cast<std::uint32_t>(key_size);
        entries_.push_back(e);
    }

    /** @brief Replaces the text of entry i, moving the later fields. */
    void replace_(std::size_t i, std::string_view text)
    {
        entry &e = entries_[i];
        const std::size_t old_size = e.size;
        detail::check_fields_size(text_.size() - old_size + text.size());
        text_.replace(e.begin, old_size, text.data(), text.size());
        e.size = static_cast<std::uint32_t>(text.size());
        const auto delta = static_cast<std::int64_t>(text.size()) - static_cast<std::int64_t>(old_size);
        for (std::size_t j = i + 1; j < entries_.size(); ++j)
        {
            entries_[j].begin = static_cast<std::uint32_t>(static_cast<std::int64_t>(entries_[j].begin) + delta);
        }
    }

    /** @brief Every field, each starting with a comma, in insertion order. This is also the serialized form. */
    std::string text_;
    /** @brief Where each field lies in text_, in the same order. */
    std::vector<entry> entries_;
};

namespace detail
{

/** @brief Always false, but depends on its arguments, so a static_assert can use it in a discarded branch. */
template <typename... T>
inline constexpr bool dependent_false_v = false;

/** @brief Whether a type is a character type that jspdlog does not encode. */
template <typename T>
inline constexpr bool is_rejected_char_v =
    std::is_same_v<T, wchar_t> || std::is_same_v<T, char16_t> || std::is_same_v<T, char32_t>
#ifdef __cpp_char8_t
    || std::is_same_v<T, char8_t>
#endif
    ;

/** @brief Whether a type is a std::optional. */
template <typename T>
inline constexpr bool is_optional_v = false;
template <typename T>
inline constexpr bool is_optional_v<std::optional<T>> = true;

/** @brief Whether a type is a std::variant. */
template <typename T>
inline constexpr bool is_variant_v = false;
template <typename... Ts>
inline constexpr bool is_variant_v<std::variant<Ts...>> = true;

/** @brief Whether a type is a std::chrono::duration. */
template <typename T>
inline constexpr bool is_duration_v = false;
template <typename Rep, typename Period>
inline constexpr bool is_duration_v<std::chrono::duration<Rep, Period>> = true;

/** @brief Whether a type is a std::chrono::time_point of any clock. */
template <typename T>
inline constexpr bool is_time_point_v = false;
template <typename Clock, typename Duration>
inline constexpr bool is_time_point_v<std::chrono::time_point<Clock, Duration>> = true;

/** @brief Whether a type is a std::pair or a std::tuple. A std::array is a range, not a tuple, here. */
template <typename T>
inline constexpr bool is_tuple_like_v = false;
template <typename A, typename B>
inline constexpr bool is_tuple_like_v<std::pair<A, B>> = true;
template <typename... Ts>
inline constexpr bool is_tuple_like_v<std::tuple<Ts...>> = true;

/** @brief Detects begin and end, found through ADL like a range-based for does. */
namespace range_adl
{
using std::begin;
using std::end;

template <typename T, typename = void>
struct has_begin_end : std::false_type
{
};

template <typename T>
struct has_begin_end<
    T,
    std::void_t<decltype(begin(std::declval<const T &>())), decltype(end(std::declval<const T &>()))>> : std::true_type
{
};

template <typename T>
using element_t = std::remove_cv_t<std::remove_reference_t<decltype(*begin(std::declval<const T &>()))>>;
} // namespace range_adl

/** @brief Whether a type has begin and end, and is not a range of itself, like std::filesystem::path. */
template <typename T, typename = void>
inline constexpr bool is_range_v = false;
template <typename T>
inline constexpr bool is_range_v<T, std::enable_if_t<range_adl::has_begin_end<T>::value>> =
    !std::is_same_v<range_adl::element_t<T>, T>;

/**
 * @brief Whether a type is a path like std::filesystem::path, which is a range of itself with a u8string function. The
 * check does not need the std::filesystem header.
 */
template <typename T, typename = void>
inline constexpr bool is_path_v = false;
template <typename T>
inline constexpr bool is_path_v<
    T,
    std::void_t<
        std::enable_if_t<std::is_same_v<range_adl::element_t<T>, T>>,
        decltype(std::declval<const T &>().u8string())>> = true;

/** @brief Whether a type is a map whose keys convert to std::string_view. */
template <typename T, typename = void>
inline constexpr bool is_string_keyed_map_v = false;
template <typename T>
inline constexpr bool is_string_keyed_map_v<
    T,
    std::void_t<typename T::key_type, typename T::mapped_type, std::enable_if_t<is_range_v<T>>>> =
    std::is_convertible_v<const typename T::key_type &, std::string_view>;

/** @brief Whether serializer<T> has a write function for a json_writer. */
template <typename T, typename = void>
inline constexpr bool has_serializer_v = false;
template <typename T>
inline constexpr bool has_serializer_v<
    T,
    std::void_t<decltype(serializer<T>::write(std::declval<json_writer &>(), std::declval<const T &>()))>> = true;

/**
 * @brief Whether a type looks like nlohmann::basic_json, found without including nlohmann. Its implicit conversion
 * operator makes such a type convertible to std::string_view on MSVC, so the string branch of write_value would take it
 * and throw at run time. A serializer for the type, such as the one in jspdlog/nlohmann.h, still wins.
 */
template <typename T, typename = void>
inline constexpr bool is_basic_json_like_v = false;
template <typename T>
inline constexpr bool is_basic_json_like_v<
    T,
    std::void_t<typename T::value_t, typename T::object_t, decltype(std::declval<const T &>().is_discarded())>> = true;

/**
 * @brief Finds jspdlog_serialize by argument-dependent lookup, in the namespace of the type.
 *
 * jspdlog declares no jspdlog_serialize itself. A deleted declaration here would keep ordinary lookup from finding one
 * in the global namespace, but GCC 10 and 11 then skip argument-dependent lookup too, so there is none.
 */
namespace serialize_adl
{
/** @brief Chosen when jspdlog_serialize(json_writer &, const T &) is callable. */
template <typename T>
auto detect(int)
    -> decltype(jspdlog_serialize(std::declval<json_writer &>(), std::declval<const T &>()), std::true_type{});
/** @brief Chosen otherwise. */
template <typename T>
std::false_type detect(...);

/** @brief Calls the jspdlog_serialize that argument-dependent lookup finds. */
template <typename T>
// NOLINTNEXTLINE(misc-no-recursion): nested values recurse, and json_writer limits their depth
void call(json_writer &w, const T &v)
{
    jspdlog_serialize(w, v);
}
} // namespace serialize_adl

/** @brief Whether jspdlog_serialize(json_writer &, const T &) is found by argument-dependent lookup. */
template <typename T>
inline constexpr bool has_adl_serialize_v = decltype(serialize_adl::detect<T>(0))::value;

/** @brief Gives the functions of the header the private members of json_writer and fields. */
struct writer_access
{
    /** @brief Writes text that is already valid JSON. */
    static void scalar(json_writer &w, std::string_view text) { w.scalar_(text); }
    /** @brief Writes a string. */
    static void string(json_writer &w, std::string_view text) { w.string_(text); }
    /** @brief Writes an integer. */
    template <typename T>
    static void integer(json_writer &w, T number)
    {
        w.integer_(number);
    }
    /** @brief Writes a floating-point number. */
    template <typename T>
    static void floating(json_writer &w, T number)
    {
        w.floating_(number);
    }
    /** @brief Writes a time in UTC as a string. */
    static void utc_time(json_writer &w, const broken_down &parts, long long milliseconds)
    {
        w.utc_time_(parts, milliseconds);
    }
    /** @brief Writes fields as an object. */
    static void object(json_writer &w, const fields &f)
    {
        const std::string_view text = f.text_;
        w.separate_();
        w.out_->push_back('{');
        detail::append(*w.out_, text.empty() ? text : text.substr(1));
        w.out_->push_back('}');
        w.done_();
    }
    /** @brief Whether exactly one value was written and nothing is left open. */
    static bool complete(const json_writer &w) noexcept { return w.complete_(); }
    /** @brief Appends the keys of fields, in their order. */
    static void append_keys(const fields &f, std::vector<std::string> &keys)
    {
        for (const fields::entry &e : f.entries_)
        {
            keys.emplace_back(f.key_of_(e));
        }
    }
    /** @brief The serialized fields, each entry starting with a comma. */
    static std::string_view text(const fields &f) noexcept { return f.text_; }
};

/** @brief Multiplies by a positive factor, stopping at the limits of the type instead of overflowing. */
template <typename T>
constexpr T saturating_mul(T a, T factor) noexcept
{
    if (a == 0)
    {
        return 0;
    }
    // NOLINTBEGIN(readability-redundant-parentheses): they keep the min and max macros of windows.h out
    if constexpr (std::is_signed_v<T>)
    {
        if (a < 0)
        {
            return a < (std::numeric_limits<T>::min)() / factor ? (std::numeric_limits<T>::min)() : a * factor;
        }
    }
    return a > (std::numeric_limits<T>::max)() / factor ? (std::numeric_limits<T>::max)() : a * factor;
    // NOLINTEND(readability-redundant-parentheses)
}

/** @brief Whether an enum has a formatter, as opposed to {fmt} 9 formatting every unscoped enum as an int. */
template <typename E>
inline constexpr bool enum_has_formatter_v = std::is_default_constructible_v<spdlog::fmt_lib::formatter<E, char>>;

/** @brief Detects format_as for an enum by overload resolution, like serialize_adl does for jspdlog_serialize. */
namespace format_as_adl
{
/** @brief Chosen when format_as(E) is found. Its return type is what format_as returns. */
template <typename E>
auto detect(int) -> decltype(format_as(std::declval<E>()));
/** @brief Chosen otherwise. */
template <typename E>
void detect(...);
} // namespace format_as_adl

#if defined(FMT_VERSION) && FMT_VERSION >= 100000
/** @brief What format_as returns for an enum, or void when there is none. */
template <typename E>
using format_as_result_t = decltype(format_as_adl::detect<E>(0));
#else
/** @brief void: {fmt} 9 has no format_as. */
template <typename E>
using format_as_result_t = void;
#endif

/**
 * @brief Writes an enum as its name if {fmt} has a formatter or format_as for it, and otherwise as its number. A
 * format_as that returns an integer gives a number.
 */
template <typename E>
void write_enum(json_writer &w, E e)
{
    using format_as_result = format_as_result_t<E>;
    if constexpr (std::is_integral_v<format_as_result>)
    {
        writer_access::integer(w, format_as(e));
    }
    else if constexpr (!std::is_void_v<format_as_result> || enum_has_formatter_v<E>)
    {
        spdlog::memory_buf_t name;
        spdlog::fmt_lib::format_to(std::back_inserter(name), "{}", e);
        writer_access::string(w, std::string_view{name.data(), name.size()});
    }
    else
    {
        writer_access::integer(w, static_cast<std::underlying_type_t<E>>(e));
    }
}

/**
 * @brief Writes a duration in milliseconds.
 *
 * It is an integer if the representation is an integer and a tick is a whole number of milliseconds, and a
 * floating-point number otherwise. So the JSON type depends only on the C++ type. A huge integer duration stops at the
 * limits of long long instead of wrapping.
 */
template <typename Rep, typename Period>
void write_duration(json_writer &w, std::chrono::duration<Rep, Period> d)
{
    using ms_ratio = std::ratio_divide<Period, std::milli>; // how many milliseconds one tick is
    if constexpr (std::is_integral_v<Rep> && ms_ratio::den == 1)
    {
        using wide = std::conditional_t<std::is_signed_v<Rep>, long long, unsigned long long>;
        writer_access::integer(w, saturating_mul(static_cast<wide>(d.count()), static_cast<wide>(ms_ratio::num)));
    }
    else
    {
        writer_access::floating(w, std::chrono::duration<double, std::milli>(d).count());
    }
}

/** @brief The most milliseconds floor_milliseconds returns, far outside the years 0 to 9999. */
inline constexpr long long MAX_TIME_POINT_MS = LLONG_MAX / 2;

/** @brief Whole milliseconds of a duration, rounded toward negative infinity, stopping at MAX_TIME_POINT_MS. */
template <typename Rep, typename Period>
long long floor_milliseconds(std::chrono::duration<Rep, Period> d) noexcept
{
    using ms_ratio = std::ratio_divide<Period, std::milli>;
    if constexpr (std::is_integral_v<Rep>)
    {
        if constexpr (ms_ratio::den == 1)
        {
            using wide = std::conditional_t<std::is_signed_v<Rep>, long long, unsigned long long>;
            const wide ms = saturating_mul(static_cast<wide>(d.count()), static_cast<wide>(ms_ratio::num));
            if constexpr (std::is_signed_v<Rep>)
            {
                return ms;
            }
            else
            {
                return ms > static_cast<unsigned long long>(MAX_TIME_POINT_MS) ? MAX_TIME_POINT_MS
                                                                               : static_cast<long long>(ms);
            }
        }
        else
        {
            return static_cast<long long>(std::chrono::floor<std::chrono::milliseconds>(d).count());
        }
    }
    else
    {
        const double ms = std::floor(std::chrono::duration<double, std::milli>(d).count());
        constexpr auto LIMIT = static_cast<double>(MAX_TIME_POINT_MS);
        if (ms <= -LIMIT)
        {
            return -MAX_TIME_POINT_MS;
        }
        if (ms < LIMIT)
        {
            return static_cast<long long>(ms);
        }
        return MAX_TIME_POINT_MS; // also NaN, which compares false with everything
    }
}

/**
 * @brief Writes a time point as an RFC 3339 UTC string with milliseconds.
 *
 * It rounds toward negative infinity, so times before 1970 also get 0 to 999 milliseconds. RFC 3339 cannot write years
 * outside 0000 to 9999, so they become null.
 */
template <typename Clock, typename Duration>
void write_time_point(json_writer &w, const std::chrono::time_point<Clock, Duration> &tp)
{
    static_assert(
        std::is_same_v<Clock, std::chrono::system_clock>,
        "jspdlog: only system_clock time points have a defined epoch; convert other clocks to system_clock first"
    );
    static constexpr long long MS_PER_SECOND = 1000;
    const long long ms = floor_milliseconds(tp.time_since_epoch());
    long long second = ms / MS_PER_SECOND;
    long long fraction = ms % MS_PER_SECOND;
    if (fraction < 0)
    {
        fraction += MS_PER_SECOND;
        --second;
    }
    broken_down parts;
    if (!break_down(second, false, parts))
    {
        writer_access::scalar(w, "null");
        return;
    }
    writer_access::utc_time(w, parts, fraction);
}

/** @brief Whether a range declares bool as its value type, as a std::vector of bool does. */
template <typename R, typename = void>
inline constexpr bool has_bool_value_type_v = false;
template <typename R>
inline constexpr bool has_bool_value_type_v<R, std::void_t<typename R::value_type>> =
    std::is_same_v<typename R::value_type, bool>;

/**
 * @brief Writes the elements of a range as an array. A range of bool may hand out proxy objects instead of bool, as a
 * std::vector of bool does in libc++, so its elements are converted to bool first.
 */
template <typename R>
void write_array(json_writer &w, const R &r)
{
    w.begin_array();
    for (const auto &e : r)
    {
        if constexpr (has_bool_value_type_v<R>)
        {
            const bool b = e; // a conversion, not a cast, so it is not useless when e is a bool already
            w.value(b);
        }
        else
        {
            w.value(e);
        }
    }
    w.end_array();
}

/** @brief Writes a map with string-like keys as an object. */
template <typename M>
void write_object(json_writer &w, const M &m)
{
    w.begin_object();
    for (const auto &entry : m)
    {
        w.key(std::string_view(entry.first));
        w.value(entry.second);
    }
    w.end_object();
}

/** @brief The string written for a redacted_value. */
inline constexpr std::string_view REDACTED_TEXT = "[redacted]";

/** @brief Whether a type is a masked_value. */
template <typename T>
inline constexpr bool is_masked_value_v = false;
template <typename Text>
inline constexpr bool is_masked_value_v<masked_value<Text>> = true;

/** @brief The size of the character of text that starts at at. That is a code point, or one byte of invalid UTF-8. */
inline std::size_t masked_character_size(std::string_view text, std::size_t at) noexcept
{
    const auto *const p = reinterpret_cast<const unsigned char *>(text.data()) + at;
    if (*p < 0x80U)
    {
        return 1;
    }
    const utf8_step step = next_utf8(p, reinterpret_cast<const unsigned char *>(text.data() + text.size()));
    return step.valid ? step.size : 1;
}

/**
 * @brief Writes text as a string with every character but the last keep_last replaced by *. A text of keep_last
 * characters or fewer is masked completely.
 */
inline void write_masked(json_writer &w, std::string_view text, std::size_t keep_last)
{
    std::size_t characters = 0;
    for (std::size_t at = 0; at < text.size(); at += masked_character_size(text, at))
    {
        ++characters;
    }
    spdlog::memory_buf_t out;
    std::size_t at = 0;
    for (std::size_t hidden = characters > keep_last ? characters - keep_last : characters; hidden > 0; --hidden)
    {
        out.push_back('*');
        at += masked_character_size(text, at);
    }
    append(out, text.substr(at));
    writer_access::string(w, std::string_view{out.data(), out.size()});
}

/** @brief Writes a masked_value, or null when it holds a null C string. */
template <typename Text>
void write_masked_value(json_writer &w, const masked_value<Text> &v)
{
    using text_type = std::remove_cv_t<std::remove_reference_t<Text>>;
    if constexpr (std::is_pointer_v<text_type>)
    {
        if (v.text == nullptr)
        {
            writer_access::scalar(w, "null");
            return;
        }
        write_masked(w, std::string_view{v.text}, v.keep_last);
    }
    else if constexpr (is_char_array_v<text_type>)
    {
        write_masked(w, char_array_view(v.text), v.keep_last);
    }
    else
    {
        write_masked(w, std::string_view(v.text), v.keep_last);
    }
}

/** @brief Whether a type is a hex_value or a base64_value. */
template <typename T>
inline constexpr bool is_hex_value_v = false;
template <typename Bytes>
inline constexpr bool is_hex_value_v<hex_value<Bytes>> = true;
template <typename T>
inline constexpr bool is_base64_value_v = false;
template <typename Bytes>
inline constexpr bool is_base64_value_v<base64_value<Bytes>> = true;

/** @brief The value of a byte of any of the byte types. */
inline unsigned byte_value(std::byte b) noexcept
{
    return std::to_integer<unsigned>(b);
}
/** @brief The same for an unsigned char. */
inline unsigned byte_value(unsigned char b) noexcept
{
    return b;
}
/** @brief The same for a char, whatever its sign. */
inline unsigned byte_value(char b) noexcept
{
    return static_cast<unsigned char>(b);
}

/** @brief Writes bytes as a string of lowercase hex digits. */
template <typename R>
void write_hex(json_writer &w, const R &bytes)
{
    spdlog::memory_buf_t out;
    out.push_back('"');
    const auto *const data = std::data(bytes);
    for (std::size_t i = 0; i < std::size(bytes); ++i)
    {
        const unsigned b = byte_value(data[i]);
        out.push_back(HEX_DIGITS[b >> 4U]);
        out.push_back(HEX_DIGITS[b & 0x0FU]);
    }
    out.push_back('"');
    // Hex digits need no escaping.
    writer_access::scalar(w, std::string_view{out.data(), out.size()});
}

/** @brief Writes bytes as a string of Base64 with padding. */
template <typename R>
void write_base64(json_writer &w, const R &bytes)
{
    static constexpr std::string_view ALPHABET = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static constexpr std::size_t GROUP = 3; // three bytes give four characters of six bits each
    static constexpr unsigned SIX_BITS = 0x3FU;
    spdlog::memory_buf_t out;
    out.push_back('"');
    const auto *const data = std::data(bytes);
    const std::size_t size = std::size(bytes);
    for (std::size_t at = 0; at < size; at += GROUP)
    {
        const std::size_t count = (std::min)(size - at, GROUP);
        unsigned bits = byte_value(data[at]) << 16U;
        if (count > 1)
        {
            bits |= byte_value(data[at + 1]) << 8U;
        }
        if (count > 2)
        {
            bits |= byte_value(data[at + 2]);
        }
        out.push_back(ALPHABET[bits >> 18U]);
        out.push_back(ALPHABET[(bits >> 12U) & SIX_BITS]);
        out.push_back(count > 1 ? ALPHABET[(bits >> 6U) & SIX_BITS] : '=');
        out.push_back(count > 2 ? ALPHABET[bits & SIX_BITS] : '=');
    }
    out.push_back('"');
    // No character of Base64 needs escaping.
    writer_access::scalar(w, std::string_view{out.data(), out.size()});
}

/**
 * @brief Writes a path type such as std::filesystem::path as the UTF-8 string that u8string gives.
 *
 * u8string can throw for a path that has no UTF-8 form, which happens on Windows.
 */
template <typename P>
void write_path(json_writer &w, const P &path)
{
    // A std::string before C++20, a std::u8string from then on.
    const auto text = path.u8string();
    if constexpr (std::is_same_v<typename std::remove_cv_t<decltype(text)>::value_type, char>)
    {
        writer_access::string(w, text);
    }
    else
    {
        writer_access::string(w, std::string_view{reinterpret_cast<const char *>(text.data()), text.size()});
    }
}

/** @brief Writes a std::pair or std::tuple as an array. */
template <typename T>
void write_tuple(json_writer &w, const T &t)
{
    w.begin_array();
    std::apply([&w](const auto &...e) { (w.value(e), ...); }, t);
    w.end_array();
}

/** @brief Writes the active alternative of a variant, or null when it is valueless. */
template <typename... Ts>
void write_variant(json_writer &w, const std::variant<Ts...> &v)
{
    if (v.valueless_by_exception())
    {
        writer_access::scalar(w, "null");
        return;
    }
    std::visit([&w](const auto &alternative) { w.value(alternative); }, v);
}

/** @brief Removes a leading class or struct, which MSVC writes in front of a type name. */
inline void strip_class_keyword(std::string &name)
{
    for (const std::string_view keyword : {std::string_view{"class "}, std::string_view{"struct "}})
    {
        if (name.compare(0, keyword.size(), keyword) == 0)
        {
            name.erase(0, keyword.size());
            return;
        }
    }
}

/**
 * @brief Makes a type name the same on every compiler and standard library.
 *
 * It removes the class or struct keyword and the libc++ inline namespace. For the type that std::throw_with_nested
 * throws, it gives the user's type instead of the library's wrapper template, such as std::_Nested_exception of T on
 * libstdc++ and MSVC. A name that does not look like such a wrapper stays as it is.
 */
inline std::string normalize_type_name(std::string name, bool nested)
{
    static constexpr std::string_view LIBCXX_NAMESPACE = "std::__1::";
    for (std::size_t at = name.find(LIBCXX_NAMESPACE); at != std::string::npos; at = name.find(LIBCXX_NAMESPACE, at))
    {
        name.replace(at, LIBCXX_NAMESPACE.size(), "std::");
    }
    strip_class_keyword(name);
    static constexpr std::string_view STD_NAMESPACE = "std::";
    if (nested && name.compare(0, STD_NAMESPACE.size(), STD_NAMESPACE) == 0)
    {
        const std::size_t open = name.find('<');
        const std::size_t close = name.rfind('>');
        if (open != std::string::npos && close != std::string::npos && close > open + 1)
        {
            name = name.substr(open + 1, close - open - 1);
            strip_class_keyword(name);
        }
    }
    return name;
}

/** @brief The name of the dynamic type of an exception, demangled where the compiler mangles it. */
// NOLINTNEXTLINE(modernize-use-string-view): only the build without RTTI returns a literal; the others build a name
inline std::string exception_type_name(const std::exception &ex)
{
#if JSPDLOG_DETAIL_HAS_RTTI
    const char *raw = typeid(ex).name();
#if JSPDLOG_DETAIL_HAS_CXXABI
    int status = 0;
    const std::unique_ptr<char, void (*)(void *)> demangled(
        abi::__cxa_demangle(raw, nullptr, nullptr, &status), &std::free
    );
    std::string name = status == 0 && demangled ? demangled.get() : raw;
#else
    std::string name = raw; // MSVC: "class std::runtime_error"
#endif
    return normalize_type_name(std::move(name), dynamic_cast<const std::nested_exception *>(&ex) != nullptr);
#else
    (void)ex;
    return "std::exception"; // no RTTI: the static type is all there is
#endif
}

/** @brief The type written for an exception that is not a std::exception. */
inline constexpr std::string_view UNKNOWN_EXCEPTION_TYPE = "unknown";

/** @brief The type written for a std::error_code. */
inline constexpr std::string_view ERROR_CODE_TYPE = "std::error_code";

/** @brief The code and the category of a std::error_code or std::system_error, as the visitors pass them on. */
struct error_code_info
{
    /** @brief The value of the code. */
    int code = 0;
    /** @brief The name of the category, or an empty view for a category without a name. */
    std::string_view category;
};

/** @brief Returns the code and the category of an error code. */
inline error_code_info make_error_code_info(const std::error_code &ec) noexcept
{
    const char *name = ec.category().name();
    return {ec.value(), name != nullptr ? std::string_view{name} : std::string_view{}};
}

/**
 * @brief Calls visit(type, message, code) for ex and then for each nested cause, outermost first, with at most
 * MAX_EXCEPTION_DEPTH causes.
 *
 * The message is an empty optional for a cause that is not a std::exception. Nothing more is known about such a cause,
 * so it ends the chain. A std::nested_exception that holds no cause, such as one thrown by std::throw_with_nested
 * outside a handler, also ends the chain, because std::rethrow_if_nested would call std::terminate for it. The code is
 * an empty optional unless the exception is a std::system_error, which needs RTTI to find out.
 */
template <typename Visit>
// NOLINTNEXTLINE(misc-no-recursion): the recursion stops at MAX_EXCEPTION_DEPTH
void visit_exception_chain(const std::exception &ex, const Visit &visit, int depth = 0)
{
    const std::string type = exception_type_name(ex);
    const char *what = ex.what();
    std::optional<error_code_info> code;
#if JSPDLOG_DETAIL_HAS_RTTI
    if (const auto *system = dynamic_cast<const std::system_error *>(&ex))
    {
        code = make_error_code_info(system->code());
    }
#endif
    visit(std::string_view{type}, std::optional<std::string_view>{what != nullptr ? what : ""}, code);
#if JSPDLOG_DETAIL_HAS_RTTI
    const auto *nested = dynamic_cast<const std::nested_exception *>(&ex);
    if (depth < MAX_EXCEPTION_DEPTH && nested != nullptr && nested->nested_ptr() != nullptr)
    {
        try
        {
            nested->rethrow_nested();
        }
        catch (const std::exception &cause)
        {
            visit_exception_chain(cause, visit, depth + 1);
        }
        catch (...)
        {
            visit(UNKNOWN_EXCEPTION_TYPE, std::optional<std::string_view>{}, std::optional<error_code_info>{});
        }
    }
#else
    (void)depth;
#endif
}

/** @brief The same for the exception behind a pointer that holds one. */
template <typename Visit>
void visit_exception_ptr(const std::exception_ptr &p, const Visit &visit)
{
    try
    {
        std::rethrow_exception(p);
    }
    catch (const std::exception &ex)
    {
        visit_exception_chain(ex, visit);
        return;
    }
    catch (...) // NOLINT(bugprone-empty-catch): an exception of another type is visited as unknown below
    {
    }
    visit(UNKNOWN_EXCEPTION_TYPE, std::optional<std::string_view>{}, std::optional<error_code_info>{});
}

/** @brief The same for a std::error_code, which has no causes. The message comes from ec.message(). */
template <typename Visit>
void visit_error_code(const std::error_code &ec, const Visit &visit)
{
    const std::string message = ec.message();
    visit(
        ERROR_CODE_TYPE,
        std::optional<std::string_view>{message},
        std::optional<error_code_info>{make_error_code_info(ec)}
    );
}

/**
 * @brief Writes an exception value as an object with the type, the message and, for a std::error_code or a
 * std::system_error, the code and the category. Each cause is an object under cause in the object of the exception it
 * caused.
 *
 * chain(visit) calls visit for the exception and its causes, as visit_exception_chain does.
 */
template <typename Chain>
void write_exception_object(json_writer &w, const Chain &chain)
{
    int open = 0;
    chain([&](std::string_view type,
              const std::optional<std::string_view> &message,
              const std::optional<error_code_info> &code) {
        if (open > 0)
        {
            w.key("cause");
        }
        w.begin_object();
        ++open;
        w.member("type", type);
        if (message)
        {
            w.member("message", *message);
        }
        if (code)
        {
            w.member("code", code->code);
            w.member("category", code->category);
        }
    });
    for (; open > 0; --open)
    {
        w.end_object();
    }
}

/** @brief Writes an exception with its causes as a value. */
inline void write_exception(json_writer &w, const std::exception &ex)
{
    write_exception_object(w, [&ex](const auto &visit) { visit_exception_chain(ex, visit); });
}

/** @brief Writes the exception behind a pointer like write_exception, or null for a null pointer. */
inline void write_exception_ptr(json_writer &w, const std::exception_ptr &p)
{
    if (!p)
    {
        writer_access::scalar(w, "null");
        return;
    }
    write_exception_object(w, [&p](const auto &visit) { visit_exception_ptr(p, visit); });
}

/** @brief Writes a std::error_code as an object with the type, the message, the code and the category. */
inline void write_error_code(json_writer &w, const std::error_code &ec)
{
    write_exception_object(w, [&ec](const auto &visit) { visit_error_code(ec, visit); });
}

/**
 * @brief Whether write_value has a branch for the type, which means it has a JSON form. It mirrors the branches of
 * write_value, so a type is lazy exactly when none of them takes it.
 */
template <typename T>
inline constexpr bool has_json_form_v =
    std::is_arithmetic_v<T> || std::is_enum_v<T> || std::is_pointer_v<T> || is_char_array_v<T> ||
    std::is_same_v<T, std::nullptr_t> || std::is_same_v<T, std::nullopt_t> || std::is_same_v<T, std::monostate> ||
    std::is_same_v<T, raw_json> || std::is_same_v<T, fields> || std::is_same_v<T, redacted_value> ||
    is_masked_value_v<T> || is_hex_value_v<T> || is_base64_value_v<T> || is_path_v<T> || has_serializer_v<T> ||
    has_adl_serialize_v<T> || std::is_base_of_v<std::exception, T> || std::is_same_v<T, std::exception_ptr> ||
    std::is_same_v<T, std::error_code> || std::is_convertible_v<const T &, std::string_view> || is_optional_v<T> ||
    is_variant_v<T> || is_duration_v<T> || is_time_point_v<T> || is_tuple_like_v<T> || is_string_keyed_map_v<T> ||
    is_range_v<T>;

/**
 * @brief Whether a value is lazy, which means a callable that takes no arguments and has no JSON form of its own. It is
 * run when the line is written, and its result is written as the value.
 */
template <typename T>
inline constexpr bool is_lazy_value_v = std::is_class_v<T> && std::is_invocable_v<const T &> && !has_json_form_v<T>;

/**
 * @brief Writes any value that has a JSON form.
 *
 * The order matters. Built-in scalars come first and cannot be overridden. Then come the customization points, and then
 * the categories of the standard library, so a user type that is also a range can choose its own form.
 */
template <typename T>
// NOLINTNEXTLINE(misc-no-recursion): nested values recurse, and json_writer limits their depth
void write_value(json_writer &w, const T &v)
{
    using value_type = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (
        std::is_same_v<value_type, std::nullptr_t> || std::is_same_v<value_type, std::nullopt_t> ||
        std::is_same_v<value_type, std::monostate>
    )
    {
        writer_access::scalar(w, "null");
    }
    else if constexpr (std::is_same_v<value_type, bool>)
    {
        writer_access::scalar(w, v ? "true" : "false");
    }
    else if constexpr (is_rejected_char_v<value_type>)
    {
        static_assert(
            dependent_false_v<value_type>,
            "jspdlog: wchar_t, char8_t, char16_t and char32_t are rejected; convert to a UTF-8 std::string"
        );
    }
    else if constexpr (std::is_same_v<value_type, char>)
    {
        writer_access::string(w, std::string_view{&v, 1});
    }
    else if constexpr (std::is_integral_v<value_type>)
    {
        writer_access::integer(w, v);
    }
    else if constexpr (std::is_floating_point_v<value_type>)
    {
        writer_access::floating(w, v);
    }
    else if constexpr (std::is_same_v<value_type, const char *> || std::is_same_v<value_type, char *>)
    {
        if (v == nullptr)
        {
            writer_access::scalar(w, "null");
        }
        else
        {
            writer_access::string(w, std::string_view{v});
        }
    }
    else if constexpr (std::is_pointer_v<value_type>)
    {
        static_assert(
            dependent_false_v<value_type>, "jspdlog: pointers are rejected; they would otherwise convert to bool"
        );
    }
    else if constexpr (is_char_array_v<value_type>)
    {
        writer_access::string(w, char_array_view(v)); // a literal or a buffer, ends at the first null character
    }
    else if constexpr (std::is_same_v<value_type, raw_json>)
    {
        w.raw(v.value);
    }
    else if constexpr (std::is_same_v<value_type, fields>)
    {
        writer_access::object(w, v);
    }
    else if constexpr (std::is_same_v<value_type, redacted_value>)
    {
        writer_access::string(w, REDACTED_TEXT);
    }
    else if constexpr (is_masked_value_v<value_type>)
    {
        write_masked_value(w, v);
    }
    else if constexpr (is_hex_value_v<value_type>)
    {
        write_hex(w, v.bytes);
    }
    else if constexpr (is_base64_value_v<value_type>)
    {
        write_base64(w, v.bytes);
    }
    else if constexpr (has_serializer_v<value_type>)
    {
        serializer<value_type>::write(w, v);
    }
    else if constexpr (has_adl_serialize_v<value_type>)
    {
        serialize_adl::call(w, v);
    }
    else if constexpr (std::is_base_of_v<std::exception, value_type>)
    {
        write_exception(w, v);
    }
    else if constexpr (std::is_same_v<value_type, std::exception_ptr>)
    {
        write_exception_ptr(w, v);
    }
    else if constexpr (std::is_same_v<value_type, std::error_code>)
    {
        write_error_code(w, v);
    }
    else if constexpr (is_basic_json_like_v<value_type>)
    {
        static_assert(
            dependent_false_v<value_type>, "jspdlog: include <jspdlog/nlohmann.h> to log an nlohmann/json value"
        );
    }
    else if constexpr (std::is_convertible_v<const value_type &, std::string_view>)
    {
        writer_access::string(w, std::string_view(v));
    }
    else if constexpr (is_optional_v<value_type>)
    {
        if (v)
        {
            w.value(*v);
        }
        else
        {
            writer_access::scalar(w, "null");
        }
    }
    else if constexpr (is_variant_v<value_type>)
    {
        write_variant(w, v);
    }
    else if constexpr (std::is_same_v<value_type, std::byte>)
    {
        // A number on every {fmt}. {fmt} 10 and newer have a formatter for it, the only standard enum with one, which
        // would make it a string.
        writer_access::integer(w, std::to_integer<unsigned>(v));
    }
    else if constexpr (std::is_enum_v<value_type>)
    {
        write_enum(w, v);
    }
    else if constexpr (is_duration_v<value_type>)
    {
        write_duration(w, v);
    }
    else if constexpr (is_time_point_v<value_type>)
    {
        write_time_point(w, v);
    }
    else if constexpr (is_path_v<value_type>)
    {
        write_path(w, v);
    }
    else if constexpr (is_tuple_like_v<value_type>)
    {
        write_tuple(w, v);
    }
    else if constexpr (is_string_keyed_map_v<value_type>)
    {
        write_object(w, v);
    }
    else if constexpr (is_range_v<value_type>) // a map with other keys is a range of pairs, so it becomes [[key,
                                               // value], ...]
    {
        write_array(w, v);
    }
    else if constexpr (is_lazy_value_v<value_type>)
    {
        static_assert(
            dependent_false_v<value_type>,
            "jspdlog: a callable value is lazy and allowed only in the braced list of a logging call, not in a stored "
            "fields object or with()"
        );
    }
    else if constexpr (std::is_class_v<value_type> && std::is_invocable_v<value_type &>)
    {
        static_assert(
            dependent_false_v<value_type>, "jspdlog: a lazy value is called as const; remove mutable from the lambda"
        );
    }
    else
    {
        static_assert(
            dependent_false_v<value_type>,
            "jspdlog: no JSON form for this type. Define jspdlog_serialize(json_writer &, const T &) next to the type, "
            "or specialize jspdlog::serializer<T>"
        );
    }
}

} // namespace detail

template <typename T>
// NOLINTNEXTLINE(misc-no-recursion): nested values recurse, and json_writer limits their depth
void json_writer::value(const T &v)
{
    detail::write_value(*this, v);
}

/** @brief The table of level names of json_options, from trace to off. */
using level_name_table = std::array<std::string, detail::LEVEL_COUNT>;

/** @brief The timestamp of a line, as set in json_options::timestamp. */
struct timestamp_options
{
    /** @brief Key of the timestamp. An empty optional leaves the timestamp out. */
    std::optional<std::string> key = std::string{"timestamp"};
    /**
     * @brief How the timestamp is written. An RFC 3339 string cannot hold a year outside 0000 to 9999, so such a
     * timestamp is null.
     */
    timestamp_format format = timestamp_format::rfc3339_millis;
    /**
     * @brief Local time with its UTC offset, or UTC ending in Z. A time that the C library cannot give in local time is
     * written in UTC. Does not apply to epoch_millis.
     */
    spdlog::pattern_time_type time_type = spdlog::pattern_time_type::local;
};

/**
 * @brief The call site of a line, as set in json_options::source.
 *
 * Set enabled to write it. json_logger calls record their call site. Lines without one, such as those logged through a
 * plain spdlog macro without source information, have no such field.
 */
struct source_options
{
    /** @brief Whether the call site is written. */
    bool enabled = false;
    /**
     * @brief Write the call site as three fields of the line itself, under file, line and function, instead of an
     * object under key. Schemas such as ECS and OpenTelemetry want that.
     */
    bool flat = false;
    /** @brief Key of the call site object, which holds the file base name, line and function. Unused when flat. */
    std::string key = "source";
    /** @brief Key of the file inside the call site object, or of the top-level field when flat. */
    std::string file = "file";
    /** @brief Key of the line inside the call site object, or of the top-level field when flat. */
    std::string line = "line";
    /** @brief Key of the function inside the call site object, or of the top-level field when flat. */
    std::string function = "function";
};

/** @brief The keys of the exception passed first to a logging call, as set in json_options::exception. */
struct exception_options
{
    /**
     * @brief Key of the exception object in the line. In a line with such an exception it is also a reserved key, which
     * a field must not use, as reserved_keys describes.
     */
    std::string key = "error";
    /** @brief Key of the type name inside the exception object. An exception that is a field value has the key type. */
    std::string type = "type";
    /** @brief Key of the message inside the exception object. A field value has the key message. */
    std::string message = "message";
    /**
     * @brief Key of the nested cause inside the exception object, itself an exception object. A field value has the key
     * cause.
     */
    std::string cause = "cause";
    /**
     * @brief Key of the code inside the exception object, which is written for a std::error_code and a
     * std::system_error. A field value has the key code.
     */
    std::string code = "code";
    /** @brief Key of the name of the category of that code. A field value has the key category. */
    std::string category = "category";
};

namespace detail
{

/**
 * @brief The first parameter of the call_site constructor. Its constructor is explicit, so no string converts to a
 * call_site, which would make a braced list of two strings ambiguous between fields and a message.
 */
struct site_tag
{
    /** @brief The only constructor. */
    explicit site_tag() = default;
};

/** @brief The line number of an spdlog::source_loc or a std::source_location, whose types differ, as an int. */
template <typename Line>
constexpr int to_line(Line line) noexcept
{
    return static_cast<int>(line);
}

} // namespace detail

/**
 * @brief The place of a logging call, which is its file, line and function.
 *
 * A default-constructed call_site records where it is constructed, so a function that logs for its caller takes one as
 * a defaulted parameter and passes it on with json_logger::at:
 *
 * @code
 * void audit(const jspdlog::json_logger &log, std::string_view what, jspdlog::call_site where = {})
 * {
 *     log.at(where).info({"what", what}, "audit"); // the line of audit's caller
 * }
 * @endcode
 *
 * The file and function are pointers, not copies. They must outlive the logging call, which string literals and the
 * compiler's names do. With an async logger they must live as long as the queued line, because spdlog does not copy
 * them into it.
 */
class call_site
{
public:
    // The builtins are default arguments of a constructor that is not a template. GCC evaluates a builtin in the
    // default argument of a function template where the template is written instead of where it is called, which a
    // constructor default argument avoids.
    /** @brief Records the place where it is constructed. Leave every argument at its default. */
    // Implicit on purpose, so that a parameter declared as call_site where = {} works.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    constexpr call_site(
        detail::site_tag /*tag*/ = detail::site_tag{},
        const char *file = __builtin_FILE(),
        int line = __builtin_LINE(),
        const char *function = __builtin_FUNCTION()
    ) noexcept
        : file_(file), line_(line), function_(function)
    {
    }

    /**
     * @brief A call site given explicitly, for example by another logging framework. A null file or a line of 0 or less
     * means no call site, and a json_formatter leaves it out of the line. A null function is written as an empty
     * string.
     */
    [[nodiscard]] static constexpr call_site of(const char *file, int line, const char *function) noexcept
    {
        return {detail::site_tag{}, file, line, function};
    }

    /** @brief The call site of an spdlog::source_loc. */
    [[nodiscard]] static call_site of(const spdlog::source_loc &loc) noexcept
    {
        return of(loc.filename, detail::to_line(loc.line), loc.funcname);
    }

#ifdef __cpp_lib_source_location
    /** @brief The call site of a std::source_location, from C++20 on. */
    [[nodiscard]] static call_site of(const std::source_location &loc) noexcept
    {
        return of(loc.file_name(), detail::to_line(loc.line()), loc.function_name());
    }
#endif

    /** @brief The source file, as the compiler spells it. */
    [[nodiscard]] constexpr const char *file() const noexcept { return file_; }
    /** @brief The line of the call. */
    [[nodiscard]] constexpr int line() const noexcept { return line_; }
    /** @brief The name of the calling function, which depends on the compiler or on where the call site came from. */
    [[nodiscard]] constexpr const char *function() const noexcept { return function_; }

private:
    /** @brief The source file. */
    const char *file_;
    /** @brief The line of the call. */
    int line_;
    /** @brief The name of the calling function. */
    const char *function_;
};

/**
 * @brief A key that a line has twice, as json_options::on_duplicate_key gets it. The views are valid during the call
 * only.
 */
struct duplicate_key
{
    /** @brief The key as the line has it, without quotes. A character that JSON escapes is still escaped. */
    std::string_view key;
    /** @brief The name of the logger that wrote the line. */
    std::string_view logger;
    /**
     * @brief The place of the logging call.
     *
     * For a line without one, such as an error report, the file and the function are empty and the line is 0. Neither
     * is ever null, so a function can make strings of them.
     */
    call_site where;
};

/**
 * @brief A json_options::on_duplicate_key that prints the key, the logger and the call site to stderr, and then calls
 * std::terminate. testing::stable_options uses it.
 */
[[noreturn]] inline void terminate_on_duplicate_key(const duplicate_key &found) noexcept
{
    const auto text = [](const char *s) { return std::string_view{s != nullptr ? s : ""}; };
    std::string report = "jspdlog: the key \"";
    report.append(found.key).append("\" appears twice in a line of logger \"").append(found.logger);
    report.append("\", logged at ").append(text(found.where.file())).append(":");
    report.append(std::to_string(found.where.line())).append(" (").append(text(found.where.function())).append(")\n");
    static_cast<void>(std::fputs(report.c_str(), stderr));
    static_cast<void>(std::fflush(stderr));
    std::terminate();
}

/**
 * @brief Settings of a sink's output. The json_formatter of the sink applies them, and checks the keys for duplicates
 * when it is created.
 *
 * The key members control the header fields, which always appear in this order: timestamp, logger, level, severity,
 * process, thread, source. They are followed by the static_fields, the fields and then the message. With max_line_size,
 * a line that is too long also has truncated_key after the static fields. A string renames a field, and an empty
 * optional leaves it out. A key is written as it is given, so it must be valid UTF-8 with no quote, backslash or
 * control character. The formatter rejects any other key. With every optional field left out, the call site off and no
 * static fields, a line that is not shortened holds only the fields and the message.
 *
 * A group, such as timestamp, source or exception, holds several members that configure one JSON value. A value that is
 * only a key stays a flat optional string.
 */
struct json_options
{
    /** @brief The timestamp: its key, how it is written and in which time zone. */
    timestamp_options timestamp;
    /** @brief Key of the logger name. */
    std::optional<std::string> logger_key = std::string{"logger"};
    /** @brief Key of the level name, as spdlog spells it (for example warning) unless level_names says otherwise. */
    std::optional<std::string> level_key = std::string{"level"};
    /**
     * @brief Names written under level_key, indexed by level from trace to off. An empty optional uses spdlog's names,
     * including names set with SPDLOG_LEVEL_NAMES.
     */
    std::optional<level_name_table> level_names;
    /** @brief Key of a numeric severity, written right after the level. Off by default. */
    std::optional<std::string> severity_key;
    /**
     * @brief The numbers written under severity_key, indexed like level_names. The default is the first OpenTelemetry
     * severity number of each level's range, which is TRACE 1, DEBUG 5, INFO 9, WARN 13, ERROR 17 and FATAL 21, and 0
     * for off.
     */
    std::array<int, detail::LEVEL_COUNT> severity_numbers = detail::DEFAULT_SEVERITY_NUMBERS;
    /** @brief Key of the process id, written as a number. */
    std::optional<std::string> process_key = std::string{"process"};
    /** @brief Key of the thread id, written as a number. */
    std::optional<std::string> thread_key = std::string{"thread"};
    /** @brief The call site: whether it is written, in which form and under which keys. Off by default. */
    source_options source;
    /** @brief Key of the message. It is not optional, because a message from outside jspdlog needs a place to go. */
    std::string message_key = "message";
    /** @brief The keys of the exception passed first to a logging call. */
    exception_options exception;

    /**
     * @brief The line terminator. By default it is a line feed on every platform, as JSON Lines requires, whatever
     * SPDLOG_EOL says.
     *
     * spdlog's sinks write it unchanged. Set a carriage return and a line feed for CR LF, or an empty string for sinks
     * that frame messages themselves.
     */
    std::string eol = "\n";

    /**
     * @brief The longest line in bytes, without the line terminator. An empty optional, the default, sets no limit.
     *
     * A longer line is written again in short form. It holds the header fields, the static fields, truncated_key with
     * the size the line would have had, and then what still fits. The message is chosen first, whole or cut at a
     * character boundary. Then the exception of the call, and then each field in its order, each of them whole or not
     * at all. They are written in the usual order. A limit below the size of the header fields, the static fields and
     * the truncated field gives a line with just those. Set it below what the log pipeline accepts, such as the 16 KiB
     * at which Docker splits lines.
     */
    std::optional<std::size_t> max_line_size;

    /** @brief Key of the size that a line cut by max_line_size would have had. A reserved key when the limit is set. */
    std::string truncated_key = "truncated";

    /**
     * @brief Fields that the formatter writes in every line, after the header fields. That includes lines of loggers
     * that jspdlog does not wrap, and error reports that use these options.
     *
     * Use them for what belongs to the deployment and not to a request, such as ecs.version, service.name or host.name.
     * Their keys are reserved keys, so a field of a line must not repeat one. None of them may be a header, source,
     * message or error key, or the truncated key when max_line_size is set. Like every key of a fields object, a key
     * that escaping would change throws at once when it is set.
     *
     * @code
     * auto options = jspdlog::presets::ecs(); // from jspdlog/presets.h
     * options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
     * @endcode
     */
    fields static_fields;

    /**
     * @brief Called when a json_logger writes a line that has a key twice. It is empty by default, and then no line is
     * checked.
     *
     * That is a field that repeats another field of the line or one of the reserved_keys, or that uses the error key in
     * a line with the exception of an exception call. It is called once per line and sink, with the first such key, and
     * the line is then written with the key twice. Use terminate_on_duplicate_key to stop the program, or a function
     * that counts or records the key.
     *
     * The check compares every key with every earlier one, so its time grows with the square of the number of fields.
     * The function runs while the sink is locked, on the worker thread of an async logger. So it must not log to that
     * sink. If it throws, that sink drops the line, and the error handler of the logger gets the exception. If an
     * spdlog v2 async_sink writes to the sink, its own handler gets it instead. Each sink of a logger has a copy of it.
     */
    std::function<void(const duplicate_key &)> on_duplicate_key;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/** @brief Throws std::invalid_argument for a key that two options give. */
[[noreturn]] inline void duplicate_option_key(const std::string &key)
{
    throw std::invalid_argument("jspdlog: json_options key \"" + key + "\" is used twice");
}

/** @brief Throws std::invalid_argument for a key of the options that escaping would change. */
[[noreturn]] inline void changed_option_key(const std::string &key)
{
    throw std::invalid_argument(
        "jspdlog: json_options key \"" + key +
        "\" is not written as it is given; use a key without quotes, backslashes, control characters or invalid UTF-8"
    );
}

/** @brief Rejects two equal keys among those that end up in one JSON object. A null entry is a key that is off. */
inline void require_distinct(std::initializer_list<const std::string *> keys)
{
    for (const auto *key = keys.begin(); key != keys.end(); ++key)
    {
        for (const auto *other = keys.begin(); other != key; ++other)
        {
            if (*key != nullptr && *other != nullptr && **key == **other)
            {
                duplicate_option_key(**key);
            }
        }
    }
}

/**
 * @brief Rejects options that would write a key twice. It checks the keys of the line, including those of the static
 * fields, the keys inside the call site object, and the keys inside an exception object.
 *
 * Every key must pass is_plain_key. Level names, severity numbers and the line terminator can be anything. The static
 * fields already have distinct, plain keys, as every fields object does.
 */
inline void validate(const json_options &o)
{
    const auto enabled = [](const std::optional<std::string> &key) { return key ? &*key : nullptr; };
    const bool flat = o.source.enabled && o.source.flat;
    const bool object = o.source.enabled && !o.source.flat;
    const std::initializer_list<const std::string *> line = {
        enabled(o.timestamp.key),
        enabled(o.logger_key),
        enabled(o.level_key),
        enabled(o.severity_key),
        enabled(o.process_key),
        enabled(o.thread_key),
        object ? &o.source.key : nullptr,
        flat ? &o.source.file : nullptr,
        flat ? &o.source.line : nullptr,
        flat ? &o.source.function : nullptr,
        &o.message_key,
        &o.exception.key,
        o.max_line_size ? &o.truncated_key : nullptr,
    };
    const auto require_plain = [](const std::string *key) {
        if (key != nullptr && !is_plain_key(*key))
        {
            changed_option_key(*key);
        }
    };
    for (const std::string *key : line)
    {
        require_plain(key);
    }
    for (const std::string *key : {
             &o.source.file,
             &o.source.line,
             &o.source.function,
             &o.exception.type,
             &o.exception.message,
             &o.exception.cause,
             &o.exception.code,
             &o.exception.category,
         })
    {
        require_plain(key);
    }
    require_distinct(line);
    for (const std::string *key : line)
    {
        if (key != nullptr && o.static_fields.contains(*key))
        {
            duplicate_option_key(*key);
        }
    }
    if (object)
    {
        require_distinct({&o.source.file, &o.source.line, &o.source.function});
    }
    require_distinct(
        {&o.exception.type, &o.exception.message, &o.exception.cause, &o.exception.code, &o.exception.category}
    );
}

} // namespace detail

/**
 * @brief Returns the keys that a field must not use in a line of a sink with these options.
 *
 * They come in the order of the line. That is the enabled header keys, then when source.enabled is set the call site
 * key, or its three keys when source.flat is set too, the keys of the static fields, the truncated key when
 * max_line_size is set, and the message key. It does not validate the options, which a json_formatter does.
 *
 * A field with one of these keys writes the key twice. Avoiding that is up to the caller. The line is written as it is,
 * and json_options::on_duplicate_key can report it. The error key is not in the list, because a field may
 * use it in a line without the exception of an exception call. In a line with one, it is reserved too, so also check
 * options.exception.key for fields that go into such lines.
 *
 * @code
 * for (const std::string &key : jspdlog::reserved_keys(options))
 * {
 *     assert(!request_fields.contains(key));
 * }
 * @endcode
 */
[[nodiscard]] inline std::vector<std::string> reserved_keys(const json_options &options)
{
    std::vector<std::string> keys;
    const auto add_enabled = [&keys](const std::optional<std::string> &key) {
        if (key)
        {
            keys.push_back(*key);
        }
    };
    add_enabled(options.timestamp.key);
    add_enabled(options.logger_key);
    add_enabled(options.level_key);
    add_enabled(options.severity_key);
    add_enabled(options.process_key);
    add_enabled(options.thread_key);
    if (options.source.enabled && options.source.flat)
    {
        keys.push_back(options.source.file);
        keys.push_back(options.source.line);
        keys.push_back(options.source.function);
    }
    else if (options.source.enabled)
    {
        keys.push_back(options.source.key);
    }
    detail::writer_access::append_keys(options.static_fields, keys);
    if (options.max_line_size)
    {
        keys.push_back(options.truncated_key);
    }
    keys.push_back(options.message_key);
    return keys;
}

/**
 * @brief An spdlog formatter that renders every message as one JSON object.
 *
 * The line holds the header fields chosen in json_options, the call site if source.enabled is set, the static fields of
 * the options, the fields of a json_logger call and the message. The call site is an object, or three fields with
 * source.flat.
 *
 * A payload written by a json_logger is split into fields, the exception of an exception call and the message. The
 * exception becomes an object under exception.key of these options, after the fields, with the member names of these
 * options. So a line follows one set of options, however many loggers share the sink. Any other message is escaped
 * whole into the message field. Raw JSON and custom serializers must supply valid values. A line longer than
 * max_line_size is written in short form, as json_options::max_line_size describes.
 *
 * No field should repeat another field, one of the reserved_keys of these options, or the error key in a line with the
 * exception of an exception call. With json_options::on_duplicate_key set, every line is checked for that.
 *
 * Like spdlog's own formatters, it keeps a timestamp cache and is called under the sink's mutex, so give each sink its
 * own instance. Install it with install_json_formatter, or call format from a callback sink.
 *
 * @code
 * auto formatter = std::make_shared<jspdlog::json_formatter>(options);
 * auto sink = std::make_shared<spdlog::sinks::callback_sink_mt>([formatter](const spdlog::details::log_msg &msg) {
 *     spdlog::memory_buf_t line;
 *     formatter->format(msg, line);
 *     send(std::string_view{line.data(), line.size()});
 * });
 * @endcode
 */
class json_formatter final : public spdlog::formatter
{
public:
    /**
     * @brief Creates a formatter for the given options.
     *
     * Throws std::invalid_argument if the options would write a key twice, or contain a key that escaping would change.
     * A key is written twice if it repeats among the line's own keys, which are the header, source, message and error
     * keys, the truncated key when max_line_size is set and the keys of the static fields. The keys inside the call
     * site object and inside the exception object must also be distinct.
     */
    explicit json_formatter(json_options options = {})
        : json_formatter(std::move(options), detail::process_token())
    {
    }

    /** @brief Appends one line, ending in the configured line terminator, to dest. */
    void format(const spdlog::details::log_msg &msg, spdlog::memory_buf_t &dest) override
    {
        const std::size_t line_start = dest.size();
        bool first = true;
        // Appends a quoted key with its colon, and for the level and the severity also the value.
        const auto key = [&](const std::string &text) {
            if (!first)
            {
                dest.push_back(',');
            }
            first = false;
            detail::append(dest, text);
        };

        dest.push_back('{');
        if (opts_.timestamp.key)
        {
            append_timestamp_(msg, dest);
            first = false;
        }
        if (opts_.logger_key)
        {
            key(logger_key_);
            detail::append_json_quoted(dest, detail::view(msg.logger_name));
        }
        if (opts_.level_key)
        {
            key(level_texts_[level_index_(msg)]);
        }
        if (opts_.severity_key)
        {
            key(severity_texts_[level_index_(msg)]);
        }
        if (opts_.process_key)
        {
            key(process_key_);
            detail::append_int(dest, detail::process_id());
        }
        if (opts_.thread_key)
        {
            key(thread_key_);
            detail::append_int(dest, msg.thread_id);
        }
        if (opts_.source.enabled && !msg.source.empty())
        {
            if (opts_.source.flat)
            {
                const std::string_view file = source_file_(msg.source);
                key(source_file_key_);
                detail::append_json_quoted(dest, file);
                key(source_line_key_);
                detail::append_int(dest, msg.source.line);
                key(source_function_key_);
                detail::append_json_quoted(
                    dest, std::string_view{msg.source.funcname != nullptr ? msg.source.funcname : ""}
                );
            }
            else
            {
                key(source_key_);
                append_source_(msg.source, dest);
            }
        }

        const auto append_fields = [&](std::string_view fields) {
            drop_first_comma_(fields, first);
            detail::append(dest, fields);
        };
        append_fields(detail::writer_access::text(opts_.static_fields));
        const std::size_t header_end = dest.size();
        const bool header_empty = first;

        const std::string_view payload = detail::view(msg.payload);
        const detail::parsed_payload parsed = detail::parse_payload(payload, token_);
        JSPDLOG_ASSERT(
            !parsed.other_token,
            "jspdlog: a payload with another module's token; pass the json_logger to that module or clone() it instead "
            "of wrap or a constructor on a shared sink"
        );
        JSPDLOG_ASSERT(
            !parsed.other_version,
            "jspdlog: a payload of another jspdlog version; every module of a process must use the same version"
        );
        if (parsed.ours)
        {
            if (opts_.on_duplicate_key)
            {
                report_duplicate_key_(msg, parsed);
            }
            append_fields(parsed.fields);
            if (!parsed.exception.empty())
            {
                key(error_key_);
                append_exception_(dest, parsed.exception);
            }
            if (!parsed.message.empty())
            {
                key(message_key_);
                detail::append(dest, parsed.message);
            }
        }
        else
        {
            key(message_key_);
            detail::append_json_quoted(dest, payload);
        }
        dest.push_back('}');
        if (dest.size() - line_start > max_line_size_)
        {
            shrink_line_(dest, line_start, header_end, header_empty, parsed, payload);
        }
        detail::append(dest, opts_.eol);
    }

    ~json_formatter() override = default;
    json_formatter &operator=(const json_formatter &) = delete;
    json_formatter(json_formatter &&) = delete;
    json_formatter &operator=(json_formatter &&) = delete;

    /** @brief Returns a copy with the same options and token and an empty timestamp cache. */
    [[nodiscard]] std::unique_ptr<spdlog::formatter> clone() const override
    {
        std::unique_ptr<json_formatter> copy(new json_formatter(*this));
        copy->cached_second_.reset();
        return copy;
    }

private:
    friend class json_logger;

    /** @brief Calls on_duplicate_key if a key appears twice in the line. */
    JSPDLOG_DETAIL_COLD void
    report_duplicate_key_(const spdlog::details::log_msg &msg, const detail::parsed_payload &parsed) const
    {
        const std::string_view exception_key =
            parsed.exception.empty() ? std::string_view{} : std::string_view{error_key_.data(), error_key_.size() - 1};
        const std::string_view key = detail::find_duplicate_key(parsed.fields, reserved_, exception_key);
        if (!key.empty())
        {
            const call_site where = call_site::of(msg.source);
            const bool known = where.file() != nullptr && where.line() > 0;
            const bool named = known && where.function() != nullptr;
            const call_site shown =
                call_site::of(known ? where.file() : "", known ? where.line() : 0, named ? where.function() : "");
            opts_.on_duplicate_key({key.substr(1, key.size() - 2), detail::view(msg.logger_name), shown});
        }
    }

    /** @brief Copies the prepared keys and tables, for clone, which saves validating and quoting them again. */
    json_formatter(const json_formatter &) = default;

    /** @brief Creates a formatter that recognizes payloads with the given token, and quotes the keys once. */
    json_formatter(json_options options, const detail::payload_token &token)
        : opts_(std::move(options)),
          token_(token),
          max_line_size_(opts_.max_line_size.value_or(SIZE_MAX)),
          message_key_(quote_key_(opts_.message_key))
    {
        detail::validate(opts_);
        const auto prepare = [](const std::optional<std::string> &key) {
            return key ? quote_key_(*key) : std::string{};
        };
        timestamp_key_ = prepare(opts_.timestamp.key);
        logger_key_ = prepare(opts_.logger_key);
        process_key_ = prepare(opts_.process_key);
        thread_key_ = prepare(opts_.thread_key);
        source_key_ = quote_key_(opts_.source.key);
        source_file_key_ = quote_key_(opts_.source.file);
        source_line_key_ = quote_key_(opts_.source.line);
        source_function_key_ = quote_key_(opts_.source.function);
        error_key_ = quote_key_(opts_.exception.key);
        error_type_key_ = quote_key_(opts_.exception.type);
        error_message_key_ = quote_key_(opts_.exception.message);
        error_cause_key_ = quote_key_(opts_.exception.cause);
        error_code_key_ = quote_key_(opts_.exception.code);
        error_category_key_ = quote_key_(opts_.exception.category);
        truncated_key_ = quote_key_(opts_.truncated_key);
        if (opts_.on_duplicate_key)
        {
            for (const std::string &key : reserved_keys(opts_))
            {
                reserved_.push_back('"' + key + '"');
            }
        }
        const std::string level_key = prepare(opts_.level_key);
        const std::string severity_key = prepare(opts_.severity_key);
        for (std::size_t i = 0; i < LEVEL_COUNT; ++i)
        {
            const std::string_view name = opts_.level_names
                                              ? std::string_view{(*opts_.level_names)[i]}
                                              : detail::level_name(static_cast<level>(static_cast<int>(i)));
            level_texts_[i] = level_key;
            detail::append_json_quoted(level_texts_[i], name);
            severity_texts_[i] = severity_key + std::to_string(opts_.severity_numbers[i]);
        }
    }

    /** @brief The number of levels, from trace to off. */
    static constexpr std::size_t LEVEL_COUNT = detail::LEVEL_COUNT;
    /** @brief The digits of the fraction of a second in each RFC 3339 style. */
    static constexpr int MILLI_DIGITS = 3;
    static constexpr int MICRO_DIGITS = 6;
    static constexpr int NANO_DIGITS = 9;
    static_assert(static_cast<std::size_t>(level::off) == LEVEL_COUNT - 1, "level::off must be the last level");

    /** @brief The index of the level of a message in the level tables, which is the level's number. */
    static std::size_t level_index_(const spdlog::details::log_msg &msg) noexcept
    {
        const auto index = static_cast<std::size_t>(detail::msg_level(msg));
        return index < LEVEL_COUNT ? index : LEVEL_COUNT - 1;
    }

    /** @brief Returns the key as a quoted JSON string followed by a colon. */
    static std::string quote_key_(const std::string &key)
    {
        std::string out;
        detail::append_json_quoted(out, key);
        out.push_back(':');
        return out;
    }

    /** @brief Removes the comma of the first entry of a line, which needs none. */
    static void drop_first_comma_(std::string_view &fields, bool &first) noexcept
    {
        if (first && !fields.empty())
        {
            fields.remove_prefix(1);
            first = false;
        }
    }

    /**
     * @brief Appends the exception object of a call with the keys of this sink, from an exception section that
     * parse_payload accepted.
     */
    void append_exception_(spdlog::memory_buf_t &dest, std::string_view section) const
    {
        if (section == "null")
        {
            detail::append(dest, section);
            return;
        }
        int open = 0;
        detail::section_exception exception;
        while (!section.empty() && detail::take_section_exception(section, exception))
        {
            if (open > 0)
            {
                dest.push_back(',');
                detail::append(dest, error_cause_key_);
            }
            dest.push_back('{');
            ++open;
            detail::append(dest, error_type_key_);
            detail::append(dest, exception.type);
            if (exception.message != "null")
            {
                dest.push_back(',');
                detail::append(dest, error_message_key_);
                detail::append(dest, exception.message);
            }
            if (!exception.code.empty())
            {
                dest.push_back(',');
                detail::append(dest, error_code_key_);
                detail::append(dest, exception.code);
                dest.push_back(',');
                detail::append(dest, error_category_key_);
                detail::append(dest, exception.category);
            }
        }
        for (; open > 0; --open)
        {
            dest.push_back('}');
        }
    }

    /**
     * @brief Writes a line longer than max_line_size again in short form, as json_options::max_line_size describes.
     *
     * dest holds the line from line_start on. Its header and static fields end at header_end, and header_empty says
     * that they wrote nothing.
     */
    JSPDLOG_DETAIL_COLD void shrink_line_(
        spdlog::memory_buf_t &dest,
        std::size_t line_start,
        std::size_t header_end,
        bool header_empty,
        const detail::parsed_payload &parsed,
        std::string_view payload
    ) const
    {
        const std::size_t original = dest.size() - line_start;
        dest.resize(header_end);
        if (!header_empty)
        {
            dest.push_back(',');
        }
        detail::append(dest, truncated_key_);
        detail::append_int(dest, original);
        // What is left for the message, the exception and the fields, counting the closing brace.
        const std::size_t used = dest.size() - line_start + 1;
        std::size_t room = used < max_line_size_ ? max_line_size_ - used : 0;

        // The message is chosen first, whole or as much of it as fits. A foreign payload is the message.
        spdlog::memory_buf_t foreign;
        std::string_view message = parsed.message;
        if (!parsed.ours)
        {
            detail::append_json_quoted(foreign, payload);
            message = std::string_view{foreign.data(), foreign.size()};
        }
        const std::size_t message_key_size = 1 + message_key_.size(); // the comma, the quoted key and the colon
        std::string_view message_start;                               // the quoted message without its closing quote
        if (!message.empty() && room >= message_key_size + 2)
        {
            message_start = detail::json_string_prefix(message, room - message_key_size);
            room -= message_key_size + message_start.size() + 1;
        }

        // Then the exception of the call, whole or not at all.
        spdlog::memory_buf_t exception;
        if (!parsed.exception.empty())
        {
            exception.push_back(',');
            detail::append(exception, error_key_);
            append_exception_(exception, parsed.exception);
            if (exception.size() <= room)
            {
                room -= exception.size();
            }
            else
            {
                exception.clear();
            }
        }

        // Then each field that still fits, in its order.
        std::string_view rest = parsed.fields;
        detail::field_entry entry;
        while (detail::next_field(rest, entry))
        {
            if (entry.text.size() <= room)
            {
                detail::append(dest, entry.text);
                room -= entry.text.size();
            }
        }
        detail::append(dest, std::string_view{exception.data(), exception.size()});
        if (!message_start.empty())
        {
            dest.push_back(',');
            detail::append(dest, message_key_);
            detail::append(dest, message_start);
            dest.push_back('"');
        }
        dest.push_back('}');
    }

    /**
     * @brief Appends the timestamp key and the timestamp in timestamp.format. That is an RFC 3339 string, null for a
     * year it cannot write, or a number of milliseconds.
     *
     * An RFC 3339 string rebuilds its cached part, which starts with the key, once per second.
     */
    void append_timestamp_(const spdlog::details::log_msg &msg, spdlog::memory_buf_t &dest)
    {
        static constexpr std::int64_t NANOS_PER_MILLI = 1'000'000;
        static constexpr std::int64_t NANOS_PER_MICRO = 1'000;
        const auto since_epoch = msg.time.time_since_epoch();
        if (opts_.timestamp.format == timestamp_format::epoch_millis)
        {
            detail::append(dest, timestamp_key_);
            detail::append_int(dest, std::chrono::floor<std::chrono::milliseconds>(since_epoch).count());
            return;
        }
        // The fraction is 0 to 999999999 nanoseconds, also for times before the epoch. std::chrono::floor is not
        // enough, because subtracting its result would overflow at the lowest time of a nanosecond clock.
        auto whole = std::chrono::duration_cast<std::chrono::seconds>(since_epoch); // toward zero
        auto fraction = std::chrono::duration_cast<std::chrono::nanoseconds>(since_epoch - whole);
        if (fraction < std::chrono::nanoseconds::zero())
        {
            fraction += std::chrono::seconds(1);
            whole -= std::chrono::seconds(1);
        }
        const std::int64_t nanos = fraction.count();
        if (!cached_second_ || whole != *cached_second_)
        {
            cache_second_(whole);
        }
        detail::append(dest, cached_prefix_);
        if (out_of_range_)
        {
            return;
        }
        // epoch_millis returned above, so what is neither micros nor nanos is rfc3339_millis.
        if (opts_.timestamp.format == timestamp_format::rfc3339_micros)
        {
            detail::append_digits(dest, nanos / NANOS_PER_MICRO, MICRO_DIGITS);
        }
        else if (opts_.timestamp.format == timestamp_format::rfc3339_nanos)
        {
            detail::append_digits(dest, nanos, NANO_DIGITS);
        }
        else
        {
            detail::append_digits(dest, nanos / NANOS_PER_MILLI, MILLI_DIGITS);
        }
        detail::append(dest, zone_);
    }

    /** @brief Builds the cached parts of the timestamp of one second, which is everything but the fraction. */
    void cache_second_(std::chrono::seconds second)
    {
        static constexpr int MINUTES_PER_HOUR = 60;
        detail::broken_down parts;
        const bool local = opts_.timestamp.time_type != spdlog::pattern_time_type::utc;
        // The cache counts as built for a second only after every part is, so an exception while building leaves it
        // empty and the next call builds it again.
        cached_second_.reset();
        const bool in_range = detail::break_down(second.count(), local, parts);
        cached_prefix_ = timestamp_key_ + (in_range ? "\"" : "null");
        if (!in_range)
        {
            out_of_range_ = true;
            cached_second_ = second;
            return;
        }
        detail::append_date_time(cached_prefix_, parts);
        cached_prefix_.push_back('.');
        zone_.clear();
        if (parts.utc)
        {
            zone_ = "Z\"";
        }
        else
        {
            const int magnitude = parts.offset_minutes < 0 ? -parts.offset_minutes : parts.offset_minutes;
            zone_.push_back(parts.offset_minutes < 0 ? '-' : '+');
            detail::append_digits(zone_, magnitude / MINUTES_PER_HOUR, 2);
            zone_.push_back(':');
            detail::append_digits(zone_, magnitude % MINUTES_PER_HOUR, 2);
            zone_.push_back('"');
        }
        out_of_range_ = false;
        cached_second_ = second;
    }

    /** @brief The base name of the file of a call site. */
    static std::string_view source_file_(const spdlog::source_loc &src) noexcept
    {
        std::string_view file{src.filename != nullptr ? src.filename : ""};
        if (const auto slash = file.find_last_of("/\\"); slash != std::string_view::npos)
        {
            file.remove_prefix(slash + 1);
        }
        return file;
    }

    /**
     * @brief Appends the call site as an object, with the base name of the file.
     *
     * Nothing is cached, because a file name pointer may be reused for different text once a dynamic call site ends.
     */
    void append_source_(const spdlog::source_loc &src, spdlog::memory_buf_t &dest) const
    {
        dest.push_back('{');
        detail::append(dest, source_file_key_);
        detail::append_json_quoted(dest, source_file_(src));
        dest.push_back(',');
        detail::append(dest, source_line_key_);
        detail::append_int(dest, src.line);
        dest.push_back(',');
        detail::append(dest, source_function_key_);
        detail::append_json_quoted(dest, std::string_view{src.funcname != nullptr ? src.funcname : ""});
        dest.push_back('}');
    }

    /** @brief The options the formatter was created with. */
    json_options opts_;
    /** @brief The token that marks payloads written by a json_logger. */
    detail::payload_token token_;
    /** @brief The longest line, without the terminator, or the largest size_t when there is no limit. */
    std::size_t max_line_size_;
    /** @brief The message key, quoted and followed by a colon. */
    std::string message_key_;
    /** @brief The header keys, quoted and followed by a colon. Empty for keys that are left out. */
    std::string timestamp_key_, logger_key_, process_key_, thread_key_, source_key_;
    /** @brief The call site keys, quoted and followed by a colon. */
    std::string source_file_key_, source_line_key_, source_function_key_;
    /** @brief The keys of the exception of a call, quoted and followed by a colon. */
    std::string error_key_, error_type_key_, error_message_key_, error_cause_key_, error_code_key_, error_category_key_;
    /** @brief The truncated key, quoted and followed by a colon. */
    std::string truncated_key_;
    /**
     * @brief The keys of reserved_keys in quotes, which report_duplicate_key_ looks for in the fields of a line. Empty
     * without json_options::on_duplicate_key.
     */
    std::vector<std::string> reserved_;
    /** @brief The level key and the level name as quoted JSON strings with a colon between them, indexed by level. */
    std::array<std::string, LEVEL_COUNT> level_texts_;
    /** @brief The quoted severity key, a colon and the severity number in decimal, indexed by level. */
    std::array<std::string, LEVEL_COUNT> severity_texts_;
    /** @brief The second of the cached timestamp part, empty before the first line. */
    std::optional<std::chrono::seconds> cached_second_;
    /** @brief Whether the cached second is in a year that RFC 3339 cannot write, so the timestamp is null. */
    bool out_of_range_ = false;
    /**
     * @brief The timestamp key with its colon, then the date and time from the opening quote to the decimal point, or
     * null when the year is out of range.
     */
    std::string cached_prefix_;
    /** @brief The UTC offset, or Z, with the closing quote. */
    std::string zone_;
};

/**
 * @brief Makes a logger that jspdlog does not wrap write JSON lines.
 *
 * Plain messages become {"message":"..."} with the header fields and the static fields of the options. Use it on the
 * default logger or on third-party loggers. It replaces the formatter of every sink of the logger, so call it in the
 * module that owns the sinks, as json_logger describes. Throws std::invalid_argument if the options would write a key
 * twice, or contain a key that escaping would change.
 */
inline void install_json_formatter(spdlog::logger &logger, const json_options &options = {})
{
    logger.set_formatter(std::make_unique<json_formatter>(options));
}

/** @brief The same for one sink, for example a sink added to a json_logger's spdlog::logger after construction. */
inline void install_json_formatter(spdlog::sinks::sink &sink, const json_options &options = {})
{
    sink.set_formatter(std::make_unique<json_formatter>(options));
}

namespace detail
{

/** @brief The parameter of the keep_formatters_t constructor, so that only keep_formatters creates one. */
struct keep_formatters_init
{
    /** @brief The only constructor. */
    explicit keep_formatters_init() = default;
};

} // namespace detail

/**
 * @brief The type of keep_formatters. It has no default constructor, so {} as the second argument of json_logger::wrap
 * means the default json_options.
 */
struct keep_formatters_t
{
    /** @brief Used by keep_formatters only. */
    explicit constexpr keep_formatters_t(detail::keep_formatters_init /*init*/) noexcept {}
};

/** @brief Passed to json_logger::wrap for a logger whose sinks have a json_formatter already, which then stays. */
// NOLINTNEXTLINE(readability-identifier-naming): a tag that callers write, named like std::nullopt
inline constexpr keep_formatters_t keep_formatters{detail::keep_formatters_init{}};

namespace detail
{

/** @brief std::type_identity for C++17, used to keep a parameter out of template argument deduction. */
template <typename T>
struct type_identity
{
    /** @brief The type itself. */
    using type = T;
};

#if JSPDLOG_DETAIL_STD_FORMAT
#if defined(__cpp_lib_format) && __cpp_lib_format >= 202311L
#define JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT 1
/** @brief The type of std::runtime_format(...). */
using runtime_format_string = decltype(std::runtime_format(std::string_view{}));
#else
#define JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT 0
/** @brief std::format has no runtime format strings before C++26, so no argument has this type. */
struct runtime_format_string
{
    runtime_format_string() = delete;
};
#endif
#else
#define JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT 1
/** @brief The type of fmt::runtime(...) in the {fmt} version in use. */
using runtime_format_string = decltype(spdlog::fmt_lib::runtime(""));
#endif

#if JSPDLOG_DETAIL_STD_FORMAT
/** @brief The text of a format string. It is std::format_string, or std::string_view in older standard libraries. */
template <typename F>
std::string_view format_text(const F &f) noexcept
{
    if constexpr (std::is_convertible_v<const F &, std::string_view>)
    {
        return f;
    }
    else
    {
        return f.get();
    }
}
#else
/** @brief The text of a format string. */
template <typename F>
spdlog::fmt_lib::string_view format_text(const F &f) noexcept
{
    return f;
}
#endif

/**
 * @brief Whether a type is a char array, such as a string literal or a buffer filled at run time. A reference parameter
 * deduces both as an array of char, so the two cannot be told apart.
 */
template <typename S>
inline constexpr bool is_char_buffer_v = std::is_array_v<S> && std::is_same_v<std::remove_extent_t<S>, char>;

/**
 * @brief Whether a call can pass a type as a message. That is a std::string, a std::string_view, a C string or a char
 * array, including string literals.
 */
template <typename S>
inline constexpr bool is_runtime_string_v =
    std::is_same_v<S, std::string> || std::is_same_v<S, std::string_view> || std::is_same_v<S, const char *> ||
    std::is_same_v<S, char *> || is_char_buffer_v<S>;

/** @brief Whether a message is a format string, which with arguments is anything {fmt} or std::format accepts as one.
 */
template <typename S, std::size_t ArgCount>
inline constexpr bool is_format_source_v =
    ArgCount != 0 && std::is_convertible_v<const S &, spdlog::fmt_lib::string_view>;

/**
 * @brief Whether a format string has a replacement field for each of arg_count arguments. A string with an explicit
 * argument index or name passes, because it can use its arguments in any way.
 *
 * {fmt} and std::format accept arguments that no field uses, which would drop them from the line without a word.
 */
constexpr bool uses_all_arguments(const char *format, std::size_t size, std::size_t arg_count) noexcept
{
    std::size_t fields = 0;
    for (std::size_t i = 0; i < size && fields < arg_count; ++i)
    {
        if (format[i] != '{')
        {
            continue;
        }
        const char next = i + 1 < size ? format[i + 1] : '\0';
        if (next == '{')
        {
            ++i; // an escaped brace
        }
        else if (next == '}' || next == ':')
        {
            ++fields; // also a width or precision taken from an argument, which is a field inside a field
        }
        else
        {
            return true;
        }
    }
    return fields >= arg_count;
}

/**
 * @brief Called for a format string with fewer fields than arguments. It is not constexpr, so a compile-time check
 * fails here and the error shows this name. A check at run time reports through JSPDLOG_ASSERT.
 */
inline void format_string_has_fewer_fields_than_arguments()
{
    JSPDLOG_ASSERT(false, "jspdlog: the format string has fewer {} than arguments; put typed values in fields");
}

/** @brief Whether a message is written as it is, which is the case for a string without arguments. */
template <typename S, std::size_t ArgCount>
inline constexpr bool is_plain_message_v = ArgCount == 0 && is_runtime_string_v<S>;

/**
 * @brief Whether a call form takes the type as its exception, as it does a std::exception, a std::exception_ptr or a
 * std::error_code.
 */
template <typename E>
inline constexpr bool is_exception_arg_v =
    std::is_base_of_v<std::exception, E> || std::is_same_v<E, std::exception_ptr> || std::is_same_v<E, std::error_code>;

/**
 * @brief Enables an overload for exceptions only. The exception parameter is a template, not a const std::exception
 * reference, because the standard library of MSVC gives std::exception a constructor that takes a const char pointer
 * and an int, so a braced list such as {"k", 1} would convert to one.
 */
template <typename E>
using if_exception = std::enable_if_t<is_exception_arg_v<E>, int>;

/**
 * @brief Enables an overload for a braced list that holds a single string, such as {"user_id"}.
 *
 * It is a key without a value. Without a deleted overload for it, the list would convert to a message, so the key would
 * be logged as the message, and a message after the list would be taken for a format argument. An array parameter
 * deduces the number of elements from the list, and a string literal passed without braces has elements of type char.
 */
template <typename T, std::size_t N>
using if_lone_string = std::enable_if_t<N == 1 && std::is_convertible_v<const T &, std::string_view>, int>;

/**
 * @brief Whether a single argument is neither a string, a format string nor a fields object, so it cannot be a message.
 *
 * A fields object is excluded because a call form with fields converts it to the per-call parameter, and a template
 * that matches the type exactly would win over that conversion. An exception is excluded because the exception call
 * forms take it.
 */
template <typename T>
inline constexpr bool is_rejected_message_v =
    !is_runtime_string_v<T> && !std::is_array_v<T> && !std::is_same_v<T, runtime_format_string> &&
    !std::is_same_v<T, fields> && !is_exception_arg_v<T>;

/**
 * @brief Views a runtime string as a std::string_view. A null C string is an empty message, and a char array ends at
 * its first null character or at its end, whichever comes first.
 */
template <typename S>
std::string_view message_view(const S &s) noexcept
{
    if constexpr (std::is_pointer_v<S>)
    {
        return s != nullptr ? std::string_view{s} : std::string_view{};
    }
    else if constexpr (std::is_array_v<S>)
    {
        return char_array_view(s);
    }
    else
    {
        return std::string_view{s};
    }
}

/** @brief How many bytes of what() the placeholder of a failed value holds at most. */
inline constexpr std::size_t MAX_PLACEHOLDER_WHAT_SIZE = 256;

/** @brief The text cut to at most limit bytes, without cutting a UTF-8 sequence in two. */
inline std::string_view cut_utf8(std::string_view text, std::size_t limit) noexcept
{
    if (text.size() <= limit)
    {
        return text;
    }
    std::size_t end = limit;
    // Back over at most the three continuation bytes of one sequence, so that other text is not dropped.
    for (int i = 0; i < 3 && end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U; ++i)
    {
        --end;
    }
    return text.substr(0, end);
}

/**
 * @brief Cuts the buffer back to size, which drops what was written before the failure, and writes a placeholder for
 * the failed part.
 *
 * The placeholder is a JSON string with what_failed, followed by the message of ex if there is one and what() returns
 * it.
 */
inline void
write_placeholder(spdlog::memory_buf_t &out, std::size_t size, std::string_view what_failed, const std::exception *ex)
{
    out.resize(size);
    spdlog::memory_buf_t text;
    append(text, "<jspdlog: ");
    append(text, what_failed);
    if (ex != nullptr)
    {
        try
        {
            if (const char *what = ex->what(); what != nullptr)
            {
                append(text, ": ");
                append(text, cut_utf8(what, MAX_PLACEHOLDER_WHAT_SIZE));
            }
        }
        catch (...) // NOLINT(bugprone-empty-catch): a what() that throws leaves the placeholder without its text
        {
        }
    }
    text.push_back('>');
    append_json_quoted(out, std::string_view{text.data(), text.size()});
}

/**
 * @brief The fields of one logging call.
 *
 * A braced list is kept as references to its keys and values, which live until the end of the full expression that
 * contains the call, and is serialized only when the line is written. So a call at a disabled level serializes nothing.
 * A fields object is referenced whole, because it is already serialized. It is not copyable. User code names it as
 * jspdlog::call_fields.
 */
class call_fields
{
public:
    /** @brief The most pairs a braced list may hold. A larger set is built as a fields object. */
    static constexpr std::size_t CAPACITY = 16;

    /** @brief Creates an empty set, for a call with an empty braced list. */
    call_fields() noexcept = default;

    /** @brief Refers to a fields object, which must outlive the call. */
    // Implicit on purpose, so that a fields object can be passed to a logging call as it is.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    call_fields(const fields &f JSPDLOG_DETAIL_LIFETIMEBOUND) noexcept
        : named_(&f)
    {
    }

    /**
     * @brief Refers to the keys and values of a braced list. A key can be anything that converts to std::string_view.
     *
     * Nothing is copied or moved, so the arguments must outlive the call, which temporaries in a braced list do.
     */
    template <typename K, typename V, typename... Rest>
    // Implicit on purpose, so that a braced list converts at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    call_fields(
        const K &key JSPDLOG_DETAIL_LIFETIMEBOUND,
        const V &value JSPDLOG_DETAIL_LIFETIMEBOUND,
        const Rest &...rest JSPDLOG_DETAIL_LIFETIMEBOUND
    ) noexcept
    {
        static_assert(sizeof...(Rest) % 2 == 0, "fields: expected key/value pairs");
        static_assert(
            (sizeof...(Rest) / 2) + 1 <= CAPACITY,
            "jspdlog: a braced list holds at most 16 fields; build a jspdlog::fields object for more"
        );
        add_(key, value, rest...);
    }

    call_fields(const call_fields &) = delete;
    call_fields &operator=(const call_fields &) = delete;
    ~call_fields() = default;

private:
    friend class jspdlog::json_logger;

    /**
     * @brief One key and value of a braced list.
     *
     * The members have no initializers, so refs_ stays uninitialized and a call writes only the entries it uses.
     */
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
    struct ref
    {
        /** @brief The key, viewed in place. */
        std::string_view key;
        /** @brief The value, which the braced list owns. */
        const void *value;
        /** @brief Writes the whole field with write_item_, which restores the type of the value. */
        void (*write)(spdlog::memory_buf_t &, const ref &);
    };

    /**
     * @brief Appends the fields, each as a comma, the key and the serialized value.
     *
     * This runs the serializers of a braced list. If one throws, a placeholder is written as the value, and only
     * std::bad_alloc is passed on.
     */
    void append_to_(spdlog::memory_buf_t &out) const
    {
        if (named_ != nullptr)
        {
            append(out, writer_access::text(*named_));
            return;
        }
        for (std::size_t i = 0; i < size_; ++i)
        {
            refs_[i].write(out, refs_[i]);
        }
    }

#ifdef _MSC_VER
// A lazy value that always throws makes the code after the call unreachable in these functions, which C4702 reports.
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
    /** @brief The function a reference stores to write its field. Value writes the value from its pointer. */
    template <void (*Value)(json_writer &, const void *)>
    static void write_item_(spdlog::memory_buf_t &out, const ref &r)
    {
        out.push_back(',');
        append_json_quoted(out, r.key);
        out.push_back(':');
        // The writer, with its record of open objects and arrays, belongs to this value only.
        json_writer w(out);
        const std::size_t value_at = out.size();
        try
        {
            Value(w, r.value);
        }
        catch (const std::bad_alloc &)
        {
            throw; // writing a placeholder would fail too
        }
        catch (const std::exception &ex)
        {
            write_placeholder(out, value_at, "serializer threw", &ex);
            return;
        }
        catch (...)
        {
            write_placeholder(out, value_at, "serializer threw", nullptr);
            return;
        }
        JSPDLOG_ASSERT(
            writer_access::complete(w), "jspdlog: a serializer left an object or array open, or wrote no value"
        );
    }

    /**
     * @brief Serializes the value behind a pointer of type V. A lazy value is run first, and its result is written.
     */
    template <typename V>
    static void write_ref_(json_writer &w, const void *p)
    {
        const V &v = *static_cast<const V *>(p);
        if constexpr (is_lazy_value_v<V>)
        {
            using result = std::decay_t<std::invoke_result_t<const V &>>;
            constexpr bool WRITABLE = !std::is_void_v<result> && !is_lazy_value_v<result>;
            static_assert(WRITABLE, "jspdlog: a lazy value must return a value");
            if constexpr (WRITABLE)
            {
                w.value(v());
            }
        }
        else
        {
            w.value(v);
        }
    }
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    /** @brief Records one pair and then the rest. */
    template <typename K, typename V, typename... Rest>
    void add_(const K &key, const V &value, const Rest &...rest) noexcept
    {
        static_assert(
            std::is_convertible_v<const K &, std::string_view>, "fields: key must be convertible to std::string_view"
        );
        refs_[size_++] = ref{
            key_view(key),
            static_cast<const void *>(std::addressof(value)),
            &write_item_<&write_ref_<V>>,
        };
        if constexpr (sizeof...(Rest) > 0)
        {
            add_(rest...);
        }
    }

    /** @brief The fields object, or null for a braced list. */
    const fields *named_ = nullptr;
    /** @brief The references of a braced list. Only the first size_ entries are written. */
    std::array<ref, CAPACITY> refs_; // NOLINT(cppcoreguidelines-pro-type-member-init,hicpp-member-init)
    /** @brief The number of entries of refs_ in use. */
    std::size_t size_ = 0;
};

/**
 * @brief The exception of an exception call. It is a pointer to a std::exception, a pointer to a std::exception_ptr,
 * which may hold nothing, or a pointer to a std::error_code. All are null for a call without an exception.
 */
// NOLINTBEGIN(misc-non-private-member-variables-in-classes): plain data that lives for one logging call
struct exception_ref
{
    /** @brief The std::exception of the call, or null. */
    const std::exception *ex = nullptr;
    /** @brief The std::exception_ptr of the call, or null. */
    const std::exception_ptr *ptr = nullptr;
    /** @brief The std::error_code of the call, or null. */
    const std::error_code *code = nullptr;
};
// NOLINTEND(misc-non-private-member-variables-in-classes)

/** @brief Refers to the exception argument of a call, which must outlive the call. */
template <typename E>
exception_ref make_exception_ref(const E &ex) noexcept
{
    if constexpr (std::is_same_v<E, std::exception_ptr>)
    {
        return {nullptr, std::addressof(ex), nullptr};
    }
    else if constexpr (std::is_same_v<E, std::error_code>)
    {
        return {nullptr, nullptr, std::addressof(ex)};
    }
    else
    {
        return {std::addressof(ex), nullptr, nullptr};
    }
}

/**
 * @brief Appends the type, message and code of the exception and of each cause, as the exception section of a payload
 * holds them. It appends nothing for a call without an exception, and null for a std::exception_ptr that holds nothing.
 */
inline void write_exception_pairs(spdlog::memory_buf_t &out, const exception_ref &exception)
{
    const auto pair = [&out](
                          std::string_view type,
                          const std::optional<std::string_view> &message,
                          const std::optional<error_code_info> &code
                      ) {
        append_json_quoted(out, type);
        if (message)
        {
            append_json_quoted(out, *message);
            if (code)
            {
                append_int(out, code->code);
                append_json_quoted(out, code->category);
            }
        }
        else
        {
            append(out, "null");
        }
    };
    if (exception.code != nullptr)
    {
        visit_error_code(*exception.code, pair);
    }
    else if (exception.ex != nullptr)
    {
        visit_exception_chain(*exception.ex, pair);
    }
    else if (exception.ptr != nullptr)
    {
        if (*exception.ptr)
        {
            visit_exception_ptr(*exception.ptr, pair);
        }
        else
        {
            append(out, "null");
        }
    }
}

/**
 * @brief Appends the exception section of a payload, as write_exception_pairs does. If writing it throws anything but
 * std::bad_alloc, the section holds one pair that says so, and the line is still written.
 */
inline void write_exception_section(spdlog::memory_buf_t &out, const exception_ref &exception)
{
    const std::size_t section_at = out.size();
    try
    {
        write_exception_pairs(out, exception);
    }
    catch (const std::bad_alloc &)
    {
        throw;
    }
    catch (...)
    {
        out.resize(section_at);
        append(out, R"("<jspdlog: exception writer threw>"null)");
    }
}

/** @brief The class that message_t names. Use message_t, which describes it. */
template <typename... Args>
class basic_message
{
public:
    /** @brief Converts the format string of a call with arguments, capturing the call site of the logging function. */
    template <typename S, std::enable_if_t<detail::is_format_source_v<S, sizeof...(Args)>, int> = 0>
    // Implicit on purpose, so that a message converts at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    JSPDLOG_DETAIL_FORMAT_CONSTEVAL basic_message(const S &s, call_site where = call_site()) noexcept
        : fmt_(s), where_(where)
    {
// Without consteval the check runs at each call, so it is left out where JSPDLOG_ASSERT would not report it. The line
// itself says when no argument was used, which log_message_ finds out at a lower cost.
#if JSPDLOG_DETAIL_FORMAT_IS_CONSTEVAL || !defined(NDEBUG) || !defined(JSPDLOG_DETAIL_DEFAULT_ASSERT)
        const spdlog::fmt_lib::string_view text = s;
        if (!detail::uses_all_arguments(text.data(), text.size(), sizeof...(Args)))
        {
            detail::format_string_has_fewer_fields_than_arguments();
        }
#endif
    }

    /** @brief Converts a message that is written as it is, capturing the call site of the logging function. */
    template <typename S, std::enable_if_t<detail::is_plain_message_v<S, sizeof...(Args)>, int> = 0>
    // Implicit on purpose, so that a message converts at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    basic_message(const S &s, call_site where = call_site()) noexcept
        : fmt_(empty_format_()), plain_(detail::message_view(s)), is_plain_(true), where_(where)
    {
    }

#if JSPDLOG_DETAIL_HAS_RUNTIME_FORMAT
    /**
     * @brief Converts fmt::runtime(...), capturing the call site of the logging function.
     *
     * It is a template that takes exactly that type, because a parameter of the type itself could be initialized from
     * braces. Then the list in info({{"user_id"}}, "message") would be a message, and the real one would be lost.
     */
    template <typename R, std::enable_if_t<std::is_same_v<R, detail::runtime_format_string>, int> = 0>
    // Implicit on purpose, so that a message converts at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    basic_message(R r, call_site where = call_site()) noexcept
        : fmt_(r), is_runtime_(true), where_(where)
    {
    }
#endif

    /** @brief Whether the message is written as it is. Then plain returns it, and otherwise format does. */
    [[nodiscard]] bool is_plain() const noexcept { return is_plain_; }
    /** @brief Whether the format string comes from fmt::runtime, which may leave arguments out on purpose. */
    [[nodiscard]] bool is_runtime() const noexcept { return is_runtime_; }
    /** @brief The text of a plain message, viewed in the caller's string. */
    [[nodiscard]] std::string_view plain() const noexcept { return plain_; }
    /** @brief The format string, which is empty for a plain message. */
    [[nodiscard]] spdlog::format_string_t<Args...> format() const noexcept { return fmt_; }
    /** @brief The call site. */
    [[nodiscard]] call_site where() const noexcept { return where_; }

private:
    /**
     * @brief The empty format string of a plain message. It is copied from a variable, because GCC 13 rejects a
     * consteval constructor called in the member initializer of a constructor that runs at run time.
     */
    static const spdlog::format_string_t<Args...> &empty_format_() noexcept
    {
        static const spdlog::format_string_t<Args...> EMPTY("");
        return EMPTY;
    }

    /** @brief The format string. */
    spdlog::format_string_t<Args...> fmt_;
    /** @brief The text of a plain message. */
    std::string_view plain_;
    /** @brief Whether the message is plain_ and not fmt_. */
    bool is_plain_ = false;
    /** @brief Whether fmt_ comes from fmt::runtime. */
    bool is_runtime_ = false;
    /** @brief The call site. */
    call_site where_;
};

} // namespace detail

/**
 * @brief The message parameter of a logging function, which holds the message of the call and the place of the call.
 *
 * Use it as the parameter type of your own wrapper that forwards a checked format string. Its arguments are deduced
 * from the other parameters.
 *
 * With arguments, the message is a format string for them. That can be a string literal, which is checked at compile
 * time where {fmt} or std::format can check it, any other compile-time format string they accept, or
 * fmt::runtime(text), which is checked at run time. A compile-time format string needs a replacement field for each
 * argument, unless it uses explicit argument indexes or names, so info("user_id", 42) does not compile instead of
 * dropping 42. Typed values belong in fields. Before C++20 the check runs at run time through JSPDLOG_ASSERT, and a
 * message that used none of its arguments usually ends with a note that says so. A message whose format string has
 * escaped braces, or that used only some of its arguments, usually has no note. Without arguments, a string literal,
 * std::string, std::string_view, C string or char array is written as it is, not as a format string, so braces stay as
 * they are. This matches spdlog. A char array ends at its first null character.
 *
 * Logging functions take it by value, so the call site is captured by default arguments and no macro is needed.
 */
template <typename... Args>
using message_t = detail::basic_message<typename detail::type_identity<Args>::type...>;

/**
 * @brief The fields parameter of a logging function, which takes a braced list or a fields object.
 *
 * Use it as the parameter type of your own wrapper, always as a const reference. A braced list then stays lazy, so its
 * values are serialized only when the line is written. A const fields & parameter would serialize them at every call,
 * also when the level is off, and it does not take a lazy value.
 *
 * @code
 * void audit(const jspdlog::json_logger &log, const jspdlog::call_fields &f, jspdlog::call_site where = {})
 * {
 *     log.at(where).info(f, "audit"); // the line of audit's caller
 * }
 *
 * audit(logger, {"user", user, "plan", [&] { return explain(q); }});
 * @endcode
 *
 * Never make a variable, a member or a queued value of this type. It refers to the keys and values, which are often
 * temporaries that end with the call. Clang warns about such a variable. To keep fields, use a fields object.
 */
using detail::call_fields;

namespace detail
{

/** @brief An empty set of fields, shared by the call forms without fields. */
inline const call_fields &empty_call_fields() noexcept
{
    static const call_fields EMPTY{};
    return EMPTY;
}

/**
 * @brief The call forms of a logger, which are trace, debug, info, warn, error and critical, and log with the level as
 * the first argument.
 *
 * Each of them takes one of these:
 *
 * - a message with its format arguments
 * - fields
 * - fields and a message
 * - an exception, with optional fields
 * - an exception and a message
 * - an exception, fields and a message
 *
 * A single argument of another type is deleted, and so is a braced list with a single string, which is a key without a
 * value. json_logger describes what they write.
 *
 * Derived provides dispatch_, which takes the level, the exception_ref, the fields, the call site and a function that
 * appends the message, and decides whether anything is written.
 */
template <typename Derived>
class call_api
{
public:
    /** @brief Writes a message, which is a format string with its arguments or a string written as it is. */
    template <typename... Args>
    void log(level lvl, message_t<Args...> m, Args &&...args) const noexcept
    {
        log_message_(lvl, {}, empty_call_fields(), m, std::forward<Args>(args)...);
    }

    /** @brief Writes a line with fields only, without a message. */
    void log(level lvl, const call_fields &f, call_site where = call_site()) const noexcept
    {
        log_fields_(lvl, {}, f, where);
    }

    /** @brief Writes fields and a message. */
    template <typename... Args>
    void log(level lvl, const call_fields &f, message_t<Args...> m, Args &&...args) const noexcept
    {
        log_message_(lvl, {}, f, m, std::forward<Args>(args)...);
    }

    /**
     * @brief Writes an exception under the error key of the sink, with optional fields and without a message.
     *
     * The fields have a default instead of a separate overload, so a braced list cannot be taken for the call site.
     */
    template <typename E, if_exception<E> = 0>
    void log(
        level lvl, const E &ex, const call_fields &f = empty_call_fields(), call_site where = call_site()
    ) const noexcept
    {
        log_fields_(lvl, make_exception_ref(ex), f, where);
    }

    /** @brief Writes an exception and a message. */
    template <typename E, if_exception<E> = 0, typename... Args>
    void log(level lvl, const E &ex, message_t<Args...> m, Args &&...args) const noexcept
    {
        log_message_(lvl, make_exception_ref(ex), empty_call_fields(), m, std::forward<Args>(args)...);
    }

    /** @brief Writes an exception, fields and a message. */
    template <typename E, if_exception<E> = 0, typename... Args>
    void log(level lvl, const E &ex, const call_fields &f, message_t<Args...> m, Args &&...args) const noexcept
    {
        log_message_(lvl, make_exception_ref(ex), f, m, std::forward<Args>(args)...);
    }

    /** @brief Rejects a single argument that is not a string. Put typed values in fields. */
    template <typename T, std::enable_if_t<is_rejected_message_v<T>, int> = 0>
    void log(level lvl, const T &) const = delete;

    /** @brief Rejects a braced list with one string, which is a key without a value. */
    template <typename T, std::size_t N, if_lone_string<T, N> = 0, typename... Rest>
    void log(level lvl, const T (&)[N], Rest &&...) const = delete;

    /** @brief Rejects an exception with such a braced list. */
    template <typename E, typename T, std::size_t N, if_exception<E> = 0, if_lone_string<T, N> = 0, typename... Rest>
    void log(level lvl, const E &, const T (&)[N], Rest &&...) const = delete;

// Defines the call forms for one level. Undefined right after use.
#define JSPDLOG_DETAIL_LEVEL_FUNCTIONS(name, lvl)                                                                      \
    template <typename... Args>                                                                                        \
    void name(message_t<Args...> m, Args &&...args) const noexcept                                                     \
    {                                                                                                                  \
        log_message_(lvl, {}, empty_call_fields(), m, std::forward<Args>(args)...);                                    \
    }                                                                                                                  \
    void name(const call_fields &f, call_site where = call_site()) const noexcept                                      \
    {                                                                                                                  \
        log_fields_(lvl, {}, f, where);                                                                                \
    }                                                                                                                  \
    template <typename... Args>                                                                                        \
    void name(const call_fields &f, message_t<Args...> m, Args &&...args) const noexcept                               \
    {                                                                                                                  \
        log_message_(lvl, {}, f, m, std::forward<Args>(args)...);                                                      \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0>                                                                         \
    void name(const E &ex, const call_fields &f = empty_call_fields(), call_site where = call_site()) const noexcept   \
    {                                                                                                                  \
        log_fields_(lvl, make_exception_ref(ex), f, where);                                                            \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0, typename... Args>                                                       \
    void name(const E &ex, message_t<Args...> m, Args &&...args) const noexcept                                        \
    {                                                                                                                  \
        log_message_(lvl, make_exception_ref(ex), empty_call_fields(), m, std::forward<Args>(args)...);                \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0, typename... Args>                                                       \
    void name(const E &ex, const call_fields &f, message_t<Args...> m, Args &&...args) const noexcept                  \
    {                                                                                                                  \
        log_message_(lvl, make_exception_ref(ex), f, m, std::forward<Args>(args)...);                                  \
    }                                                                                                                  \
    template <typename T, std::enable_if_t<is_rejected_message_v<T>, int> = 0>                                         \
    void name(const T &) const = delete;                                                                               \
    template <typename T, std::size_t N, if_lone_string<T, N> = 0, typename... Rest>                                   \
    void name(const T(&)[N], Rest &&...) const = delete;                                                               \
    template <typename E, typename T, std::size_t N, if_exception<E> = 0, if_lone_string<T, N> = 0, typename... Rest>  \
    void name(const E &, const T(&)[N], Rest &&...) const = delete;

    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(trace, level::trace)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(debug, level::debug)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(info, level::info)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(warn, level::warn)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(error, level::err)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(critical, level::critical)
#undef JSPDLOG_DETAIL_LEVEL_FUNCTIONS

private:
    friend Derived;
    /** @brief Only Derived creates one. */
    call_api() = default;

    /** @brief The logger these forms belong to. */
    [[nodiscard]] const Derived &self_() const noexcept { return static_cast<const Derived &>(*this); }

    /** @brief Writes a line with fields only. */
    void log_fields_(level lvl, exception_ref ex, const call_fields &f, call_site where) const noexcept
    {
        self_().dispatch_(lvl, ex, f, where, [](spdlog::memory_buf_t & /*out*/) {});
    }

    /** @brief Writes fields and a message. A plain message is written as it is, and a format string with its arguments.
     */
    template <typename... Args>
    void log_message_(
        level lvl, exception_ref ex, const call_fields &f, const basic_message<Args...> &m, Args &&...args
    ) const noexcept
    {
        self_().dispatch_(lvl, ex, f, m.where(), [&](spdlog::memory_buf_t &out) {
            if (m.is_plain())
            {
                append_json_quoted(out, m.plain());
                return;
            }
            // The message is formatted into its own buffer, so a formatter that throws leaves out unchanged.
            spdlog::memory_buf_t msg;
            try
            {
#if JSPDLOG_DETAIL_STD_FORMAT
                std::vformat_to(std::back_inserter(msg), format_text(m.format()), std::make_format_args(args...));
#else
                spdlog::fmt_lib::format_to(std::back_inserter(msg), m.format(), std::forward<Args>(args)...);
#endif
            }
            catch (const std::bad_alloc &)
            {
                throw; // writing a placeholder would fail too
            }
            catch (const std::exception &error)
            {
                write_placeholder(out, out.size(), "message format threw", &error);
                return;
            }
            catch (...)
            {
                write_placeholder(out, out.size(), "message format threw", nullptr);
                return;
            }
#if !JSPDLOG_DETAIL_FORMAT_IS_CONSTEVAL
            // A message that used no argument is as long as its format string, unless that has escaped braces. Reading
            // the format string only then makes the check free for the other lines.
            const auto text = format_text(m.format());
            if (!m.is_runtime() && msg.size() == text.size() &&
                !uses_all_arguments(text.data(), text.size(), sizeof...(Args)))
            {
                append(msg, " <jspdlog: the format string has fewer {} than arguments>");
            }
#endif
            append_json_quoted(out, std::string_view{msg.data(), msg.size()});
        });
    }
};

} // namespace detail

/**
 * @brief A logger that writes one JSON object per line.
 *
 * Copies share the underlying spdlog::logger, so its level, sinks and error handler apply to every copy. They also
 * share the bound fields, which are immutable. with returns a child that adds fields to every line it writes, so inner
 * code adds context without affecting its caller. Copying a json_logger copies two shared pointers. A
 * default-constructed or moved-from json_logger is a null logger, which writes nothing.
 *
 * The logging calls are const and only read the json_logger. So inner code can take a const reference, and several
 * threads can log through one json_logger, its copies and its children at once. Whether their lines are written safely
 * is up to the sinks, as in spdlog, so use the _mt sinks when logging from several threads.
 *
 * Each level has three call forms, also available through log with the level as the first argument. A message is what
 * message_t takes, which is a format string with its arguments, or a string that is written as it is.
 *
 * @code
 * logger.info("loaded {} items", n);    // a message
 * logger.info({"items", n});            // fields only, no message
 * logger.info({"items", n}, "loaded");  // fields and a message
 * logger.info({"plan", [&] { return explain(q); }}, "planned");  // a lazy value
 * @endcode
 *
 * Each level also has three call forms that take an exception first, either a std::exception, a std::exception_ptr or a
 * std::error_code. It is followed by optional fields, by a message, or by fields and a message. They write the
 * exception under json_options::exception.key, as an object with its type name and message, and its nested causes under
 * exception.cause. A std::error_code, and a std::system_error found through RTTI, also write the code under
 * exception.code and the name of its category under exception.category. The message of a std::error_code depends on
 * the system and the standard library, so filter on the code and the category. A std::exception_ptr to something else
 * is written with the type unknown and no message, and one that holds nothing is written as null. The exception comes
 * after the fields of the line, just before the message. The exception key is a reserved key in such a line, so a field
 * with that key writes it twice. Avoiding that is up to the caller. The exception is serialized only when the line is
 * processed, though its argument expression is evaluated before the call.
 *
 * @code
 * try { connect(); }
 * catch (const std::exception &ex) { logger.error(ex, {"host", host}, "connect failed"); }
 * catch (...) { logger.error(std::current_exception(), {"host", host}, "connect failed"); }
 * @endcode
 *
 * A braced list is kept as references and serialized only when the line is written, so a call at a disabled level
 * serializes nothing. A braced list holds at most 16 pairs. A value in it can be a callable that takes no arguments. It
 * runs only when the line is written, on the calling thread, and its result is the value. That happens whenever the
 * logger's level lets the call through, even if each sink then drops the line because of its own higher level. Lazy
 * values are allowed only here, not in a fields object or with. The format arguments of a call are evaluated before the
 * call. The JSPDLOG_* macros of jspdlog/macros.h also skip them when the level is off. With spdlog v1's backtrace
 * enabled, a call below the logger's level counts as written. spdlog formats it and stores it for dump_backtrace, so
 * its values are serialized and its lazy values run.
 *
 * The message is always a JSON string, and a single argument that is not a string is rejected at compile time. Put
 * values that should keep their type in fields. A braced list with a single string, such as {"user_id"}, is a key
 * without a value and is rejected too. With arguments, a string literal is a format string checked at compile time.
 * Without them, a literal, std::string, std::string_view, C string or char array is written as it is. Convert other
 * string types first.
 *
 * Every call records its file, line and function, and the formatter writes them when source.enabled is set in the
 * json_options. The function is the short name the compiler gives, which differs between compilers. A function that
 * logs for its caller records the caller's place with at.
 *
 * A line holds the header fields, the static fields of the sink, the bound fields of outer and inner loggers, the
 * fields of the call and then the message. If an inner logger's with gives a key again, the new value replaces the old
 * one where the key first appeared. A field of a call must not repeat a bound key or another key of the call, because
 * the line would then have the key twice. Avoiding that is up to the caller, as for reserved keys.
 * json_options::on_duplicate_key finds such lines.
 *
 * The options belong to the sinks. The constructors, and wrap with options, install a json_formatter on every sink of
 * the spdlog::logger, replacing what was there. They throw std::invalid_argument if the options would write a key
 * twice, or contain a key that escaping would change. So if two json_loggers share a sink, the options of the logger
 * created last apply to the lines of both, also when it was given no options. Use clone for a second logger on the same
 * sinks. wrap with keep_formatters installs nothing, for sinks that were set up with install_json_formatter. A sink
 * added to the spdlog::logger later, or shared with a plain spdlog logger, needs install_json_formatter to get JSON
 * lines.
 *
 * The logging calls, flush, flush_on and set_level are noexcept, so they are safe in destructors, in catch blocks and
 * while the stack unwinds. A sink, flush or allocation error goes to the error handler of the spdlog::logger, and the
 * line is dropped. A handler must not throw, and must not log through the logger it serves. What a handler throws is
 * ignored, but on an spdlog v1 async logger it ends the program, unless a factory of jspdlog/factories.h installed the
 * handler. noexcept does not cover the argument expressions of a call, which run before it. So in a destructor, log
 * with a braced list, and do not build a fields object or call with. A pthread_cancel that takes effect inside a
 * logging call ends the process.
 *
 * A serializer or lazy value that throws while the line is written does not lose the line. The value is written as the
 * string "<jspdlog: serializer threw: what()>", with at most 256 bytes of what(), or without what() for something that
 * is not a std::exception. If writing the exception of a call throws, it is written with the type "<jspdlog: exception
 * writer threw>" and no message. A message that fails to format, for example because a user formatter throws, is
 * written as "<jspdlog: message format threw: what()>" in the same way, and the line keeps its fields and exception.
 * Only std::bad_alloc is passed on to the error handler, and the line is dropped. fields::set and with serialize in
 * the caller's code, so they throw what a serializer throws.
 *
 * A json_formatter takes fields only from payloads with its own token, and each executable and shared library may have
 * its own token, as Windows DLLs and libraries with hidden symbols do. The token travels with a json_logger and its
 * copies. So the module that owns a sink creates the json_loggers and the error handlers for it, and other modules
 * receive a json_logger or clone one. They never construct or wrap a json_logger, call install_json_formatter or create
 * an error_handler (jspdlog/error_handler.h) with a sink that they do not own. Otherwise the line stays valid JSON, but
 * its fields appear inside the message, and a debug build reports it through JSPDLOG_ASSERT. All modules of a process
 * must use the same version of jspdlog.
 */
class json_logger : public detail::call_api<json_logger>
{
public:
    /**
     * @brief A null logger, which writes nothing.
     *
     * Every logging call is dropped before its arguments are read. should_log is false and log_level is off. set_level,
     * flush and flush_on do nothing, name and context are empty, with returns another null logger and spdlog_logger is
     * null. Use it for a member that is set later. A moved-from logger is a null logger too.
     */
    json_logger() noexcept = default;

    /**
     * @brief Creates a logger that writes to one sink, and replaces the formatter of the sink. If another json_logger
     * uses the sink, its lines follow these options from then on, so create a second logger with clone instead.
     *
     * Throws std::invalid_argument if the sink is null, if the options would write a key twice, or if they contain a
     * key that escaping would change.
     */
    json_logger(std::string name, spdlog::sink_ptr sink, const json_options &options = {})
        : json_logger(make_logger_(std::move(name), std::move(sink)), options)
    {
    }

    /** @brief Creates a logger that writes to several sinks. Replaces formatters and throws as for one sink. */
    json_logger(std::string name, spdlog::sinks_init_list sinks, const json_options &options = {})
        : json_logger(std::move(name), sinks.begin(), sinks.end(), options)
    {
    }

    /** @brief Creates a logger that writes to a range of sinks. Replaces formatters and throws as for one sink. */
    template <
        typename It,
        std::enable_if_t<std::is_constructible_v<spdlog::sink_ptr, typename std::iterator_traits<It>::reference>, int> =
            0>
    json_logger(std::string name, It first, It last, const json_options &options = {})
        : json_logger(make_logger_(std::move(name), first, last), options)
    {
    }

    /**
     * @brief Wraps an existing spdlog::logger, for example an async logger, and installs a json_formatter with the
     * options on every sink of it. Pass {} for the default options.
     *
     * The level, sinks and error handler stay as they are. Call it only in the module that owns the sinks, as the class
     * describes. In another module it would replace the owner's formatter, and the fields of the owner's lines would
     * end up inside the message. Such a module clones a json_logger instead. Throws std::invalid_argument if the logger
     * is null, and for the options like a constructor.
     */
    [[nodiscard]] static json_logger wrap(std::shared_ptr<spdlog::logger> logger, const json_options &options)
    {
        return {check_wrapped_(std::move(logger)), options};
    }

    /**
     * @brief Wraps an existing spdlog::logger without touching it, for sinks that were set up with
     * install_json_formatter.
     *
     * A sink without a json_formatter writes the payload text, as after set_pattern. Sinks set up once can be shared by
     * several wrapped loggers, each sink with its own options. The formatters must belong to the module that calls
     * wrap, as the class describes. Another module that wants its own logger clones one instead. Throws
     * std::invalid_argument if the logger is null.
     *
     * @code
     * jspdlog::install_json_formatter(*file, jspdlog::presets::ecs()); // the presets are in jspdlog/presets.h
     * jspdlog::install_json_formatter(*console, jspdlog::presets::gcp());
     * auto db = jspdlog::json_logger::wrap(
     *     std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{file, console}), jspdlog::keep_formatters
     * );
     * @endcode
     */
    [[nodiscard]] static json_logger wrap(std::shared_ptr<spdlog::logger> logger, keep_formatters_t keep)
    {
        return {check_wrapped_(std::move(logger)), keep};
    }

    /**
     * @brief Returns a child logger that adds f to every line it writes.
     *
     * The child shares this logger's spdlog::logger and keeps this logger's bound fields. Where both have a key, the
     * value from f wins and the key keeps its position. This logger is not changed, and the child's fields are
     * immutable, so any number of threads can log through the child, this logger and their copies at once. With an
     * empty f the child is a copy of this logger and shares its fields. The child of a null logger is a null logger.
     */
    [[nodiscard]] json_logger with(const fields &f) const
    {
        if (logger_ == nullptr || f.empty())
        {
            return *this;
        }
        auto ctx = std::make_shared<context_data>(ctx_());
        ctx->values.update(f);
        json_logger child = *this;
        child.context_ = std::move(ctx);
        return child;
    }

    /**
     * @brief Returns a logger with another name that shares this logger's sinks and bound fields.
     *
     * It has a new spdlog::logger, created by spdlog::logger::clone, which starts with the same sinks, level, flush
     * level and error handler. From then on its level and every other setting of the spdlog::logger are its own. An
     * error_handler (jspdlog/error_handler.h) still reports under the name it was created with. The formatters of the
     * sinks stay as they are, and the new logger writes payloads they recognize, so this is how another module gets its
     * own logger. It keeps this logger's spdlog::logger alive, so a clone of a logger from make_async_logger keeps its
     * worker. The clone of a null logger is a null logger.
     *
     * @code
     * void storage::init(const jspdlog::json_logger &app)
     * {
     *     log_ = app.clone("storage");          // its own name, the same sinks
     *     log_.set_level(jspdlog::level::warn); // the app's logger keeps its level
     * }
     * @endcode
     */
    [[nodiscard]] json_logger clone(std::string name) const
    {
        if (logger_ == nullptr)
        {
            return {};
        }
        const auto holder = std::make_shared<cloned_logger>();
        holder->source = logger_;
        holder->logger = logger_->clone(std::move(name));
        json_logger copy = *this;
        // The aliasing constructor. The pointer is the new logger, and holding it keeps both loggers alive.
        copy.logger_ = std::shared_ptr<spdlog::logger>(holder, holder->logger.get());
        return copy;
    }

    /** @brief The fields bound to this logger by with. */
    [[nodiscard]] const fields &context() const noexcept { return ctx_().values; }

    /**
     * @brief Returns the same logger with a fixed call site, as in logger.at(where).info(...).
     *
     * Every call form works, and where replaces the call site of the expression. The JSPDLOG_* macros of
     * jspdlog/macros.h also take the result. It holds a copy of this logger, so it can outlive this logger. A function
     * that logs for its caller takes a call_site parameter that defaults to {}, and passes it on here.
     */
    [[nodiscard]] located_logger at(const call_site &where) const noexcept;

    /** @brief Whether the logger writes anywhere, which means it is not a null logger. */
    explicit operator bool() const noexcept { return logger_ != nullptr; }

    /** @brief The logger name, as given at construction or taken from the wrapped spdlog::logger. */
    [[nodiscard]] const std::string &name() const noexcept
    {
        static const std::string NONE;
        return logger_ != nullptr ? logger_->name() : NONE;
    }

    /** @brief The level below which calls are dropped. Shared by every copy. */
    [[nodiscard]] level log_level() const noexcept
    {
        if (logger_ == nullptr)
        {
            return level::off;
        }
#if JSPDLOG_SPDLOG_V2
        return logger_->log_level();
#else
        return logger_->level();
#endif
    }

    /**
     * @brief Sets the level below which calls are dropped, for every logger that shares this spdlog::logger.
     *
     * That includes the copies, the children created with with(), and the logger that this one was created from with
     * with(). A logger created with clone has its own level.
     */
    void set_level(level lvl) noexcept
    {
        if (logger_ != nullptr)
        {
            logger_->set_level(lvl);
        }
    }
    /**
     * @brief Whether a call at this level would be written. Use it to skip building expensive fields or arguments.
     *
     * With spdlog v1's backtrace enabled, a call at a level that should_log rejects is still stored for dump_backtrace.
     * So guard with should_log only what the backtrace may miss.
     */
    [[nodiscard]] bool should_log(level lvl) const noexcept { return logger_ != nullptr && logger_->should_log(lvl); }
    /**
     * @brief Flushes every sink. On an async logger it queues the request behind the waiting lines without waiting for
     * the sinks to flush.
     *
     * It changes no setting, so unlike set_level and flush_on it is const, and code that only has a const json_logger
     * can call it.
     */
    void flush() const noexcept
    {
        if (logger_ == nullptr)
        {
            return;
        }
#if JSPDLOG_SPDLOG_V2
        logger_->flush();
#else
        try
        {
            logger_->flush();
        }
        catch (...) // NOLINT(bugprone-empty-catch): spdlog has already passed the error to the error handler
        {
        }
#endif
    }

    /**
     * @brief Flushes automatically after every line at this level or above. Like set_level, it applies to every logger
     * that shares the spdlog::logger.
     */
    void flush_on(level lvl) noexcept
    {
        if (logger_ != nullptr)
        {
            logger_->flush_on(lvl);
        }
    }

    /**
     * @brief The underlying spdlog::logger, for settings jspdlog does not wrap, such as the error handler. Null for a
     * null logger.
     *
     * Logging through it directly is safe, because the message is escaped into the message field. Setting a pattern or
     * formatter on it or on its sinks replaces the json_formatter, and the lines then show the payload protocol. Call
     * install_json_formatter on a sink added to it later.
     */
    [[nodiscard]] const std::shared_ptr<spdlog::logger> &spdlog_logger() const noexcept { return logger_; }

private:
    friend class detail::call_api<json_logger>;
    friend class located_logger;
    friend struct detail::logger_access;

    /** @brief What a logger and its copies share. Immutable. */
    struct context_data
    {
        /** @brief The bound fields. */
        fields values;
        /** @brief The token of the payloads, the same as in the formatter this logger installed. */
        detail::payload_token token{};
    };

    /**
     * @brief The spdlog::logger that clone created, together with the one it was created from. An spdlog v1 async
     * logger only observes its thread pool, which the source may own.
     */
    struct cloned_logger
    {
        /** @brief The logger that was cloned, released last. */
        std::shared_ptr<spdlog::logger> source;
        /** @brief The clone, released first. */
        std::shared_ptr<spdlog::logger> logger;
    };

    /** @brief Returns the logger given to wrap, and rejects a null one. */
    static std::shared_ptr<spdlog::logger> check_wrapped_(std::shared_ptr<spdlog::logger> logger)
    {
        if (!logger)
        {
            throw std::invalid_argument("jspdlog: wrap() requires a non-null logger");
        }
        return logger;
    }

    /** @brief Wraps a logger that is known not to be null. */
    json_logger(std::shared_ptr<spdlog::logger> logger, keep_formatters_t /*keep*/)
        : logger_(std::move(logger)), context_(make_context_())
    {
    }

    /** @brief Installs a json_formatter on a logger that is known not to be null. */
    json_logger(std::shared_ptr<spdlog::logger> logger, const json_options &options)
        : json_logger(std::move(logger), keep_formatters)
    {
        logger_->set_formatter(std::unique_ptr<spdlog::formatter>(new json_formatter(options, context_->token)));
    }

    /** @brief The context, or an empty one for a null logger. Immutable, so sharing it is safe. */
    [[nodiscard]] const context_data &ctx_() const noexcept
    {
        static const context_data NONE{};
        return context_ != nullptr ? *context_ : NONE;
    }

    /** @brief Creates the empty context of a root logger. */
    static std::shared_ptr<const context_data> make_context_()
    {
        auto ctx = std::make_shared<context_data>();
        ctx->token = detail::process_token();
        return ctx;
    }

    /** @brief Creates the spdlog::logger for one sink, rejecting a null sink. */
    static std::shared_ptr<spdlog::logger> make_logger_(std::string name, spdlog::sink_ptr sink)
    {
        if (!sink)
        {
            throw std::invalid_argument("jspdlog: sink must not be null");
        }
        return std::make_shared<spdlog::logger>(std::move(name), std::move(sink));
    }

    /**
     * @brief Creates the spdlog::logger for a range of sinks, rejecting null sinks. Single-pass ranges are not checked,
     * because checking would consume them.
     */
    template <typename It>
    static std::shared_ptr<spdlog::logger> make_logger_(std::string name, It first, It last)
    {
        using category = typename std::iterator_traits<It>::iterator_category;
        if constexpr (std::is_base_of_v<std::forward_iterator_tag, category>)
        {
            for (auto it = first; it != last; ++it)
            {
                if (!*it)
                {
                    throw std::invalid_argument("jspdlog: sink must not be null");
                }
            }
        }
        return std::make_shared<spdlog::logger>(std::move(name), first, last);
    }

    /**
     * @brief Whether a call at this level does any work, because the level lets it through or the spdlog v1 backtrace
     * stores it for dump_backtrace. spdlog then decides on its own whether to write the line, store it or both.
     */
    [[nodiscard]] bool processes_(level lvl) const noexcept
    {
#if JSPDLOG_SPDLOG_V2
        return should_log(lvl);
#else
        return logger_ != nullptr && (logger_->should_log(lvl) || logger_->should_backtrace());
#endif
    }

    /** @brief Writes the line if the level lets it through. Every call form ends here. */
    template <typename WriteMessage>
    void dispatch_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &f,
        call_site where,
        const WriteMessage &write_message
    ) const noexcept
    {
        if (processes_(lvl))
        {
            emit_(lvl, ex, f, where, write_message);
        }
    }

    /**
     * @brief Appends the bound fields and then the per-call fields, serializing each per-call value of a braced list.
     *
     * Keys are not compared. A per-call key that is bound, or that a braced list repeats, is written twice. That is the
     * caller's mistake, as a reserved key is, and json_options::on_duplicate_key can report it when a json_formatter
     * writes the line.
     */
    void append_props_(spdlog::memory_buf_t &out, const detail::call_fields &props) const
    {
        detail::append(out, ctx_().values.text_);
        props.append_to_(out);
    }

    /** @brief Appends the payload of one line to a buffer. emit_ runs it and hands spdlog what it throws. */
    // NOLINTBEGIN(cppcoreguidelines-avoid-const-or-ref-data-members): it lives for one logging call
    template <typename WriteMessage>
    class line_writer
    {
    public:
        /** @brief Holds the parts of one call, which outlive the writer. */
        line_writer(
            const json_logger &logger,
            detail::exception_ref ex,
            const detail::call_fields &props,
            const WriteMessage &write_message
        ) noexcept
            : logger_(logger), ex_(ex), props_(props), write_message_(write_message)
        {
        }

        /** @brief Appends the payload. */
        void operator()(spdlog::memory_buf_t &out) const
        {
            // The exception is held by reference and written here, when the line is, so a disabled level computes
            // nothing.
            detail::write_payload(
                out,
                logger_.ctx_().token,
                [&](spdlog::memory_buf_t &fields) { logger_.append_props_(fields, props_); },
                [&](spdlog::memory_buf_t &section) { detail::write_exception_section(section, ex_); }
            );
            write_message_(out);
        }

    private:
        const json_logger &logger_;
        detail::exception_ref ex_;
        const detail::call_fields &props_;
        const WriteMessage &write_message_;
    };
    // NOLINTEND(cppcoreguidelines-avoid-const-or-ref-data-members)

    /**
     * @brief Logs a payload. That is the token, the version byte, the sizes, the bound and per-call fields, the
     * exception section and then what write_message appends.
     *
     * The level is already checked, so the values of a braced list and the exception are serialized only when the line
     * is written. The payload goes to spdlog as the finished message, so spdlog does not format it into a second
     * buffer. An async logger still copies it into its queue, as it does every message. What serializing throws reaches
     * the logger's error handler through spdlog, as if spdlog had formatted the line.
     *
     * The fields are an already escaped list, each entry starting with a comma, in the order append_props_ gives. The
     * message is appended as a quoted JSON string, so it is escaped once however many sinks the logger has.
     */
    template <typename WriteMessage>
    JSPDLOG_DETAIL_NOINLINE void emit_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &props,
        call_site where,
        const WriteMessage &write_message
    ) const noexcept
    {
        const line_writer<WriteMessage> write{*this, ex, props, write_message};
        // The line type is int in spdlog v1 and unsigned in v2. The constructor of v2 reads the file name, and v2 would
        // turn a negative line into a large one, so a call site without a file or a positive line is passed as no
        // source location.
        using line_type = decltype(spdlog::source_loc{}.line);
        const spdlog::source_loc source =
            where.file() != nullptr && where.line() > 0
                ? spdlog::source_loc{where.file(), static_cast<line_type>(where.line()), where.function()}
                : spdlog::source_loc{};
        // The payload is passed as the finished message, so spdlog does not format it into a second buffer. Where that
        // would leave an error outside spdlog's error handling, log_deferred_ passes it instead.
        spdlog::memory_buf_t payload;
        try
        {
            write(payload);
        }
        catch (...)
        {
            log_deferred_(source, lvl, detail::finished_payload({}, std::current_exception()));
            return;
        }
#if JSPDLOG_SPDLOG_V2
        logger_->log(source, lvl, spdlog::string_view_t{payload.data(), payload.size()});
#else
        // spdlog v1 does not catch what storing a finished message for the backtrace throws.
        if (logger_->should_backtrace())
        {
            log_deferred_(source, lvl, detail::finished_payload({payload.data(), payload.size()}, nullptr));
            return;
        }
        try
        {
            logger_->log(source, lvl, spdlog::string_view_t{payload.data(), payload.size()});
        }
        catch (...) // NOLINT(bugprone-empty-catch): spdlog has already passed the error to the error handler
        {
        }
#endif
    }

    /**
     * @brief Logs a payload, or the exception that writing it threw, through the format string "{}", whose call spdlog
     * guards as a whole. So an error reaches the logger's error handler.
     */
    JSPDLOG_DETAIL_COLD void
    log_deferred_(const spdlog::source_loc &source, level lvl, const detail::finished_payload &finished) const noexcept
    {
        const detail::deferred_payload<detail::finished_payload> deferred{&finished};
#if JSPDLOG_SPDLOG_V2
        logger_->log(source, lvl, "{}", deferred);
#else
        try
        {
            logger_->log(source, lvl, "{}", deferred);
        }
        catch (...) // NOLINT(bugprone-empty-catch): spdlog has already passed the error to the error handler
        {
        }
#endif
    }

    /** @brief The spdlog::logger shared by every copy, or null for a null logger. */
    std::shared_ptr<spdlog::logger> logger_;
    /** @brief The bound fields and what is derived from them, shared by every copy, or null for a null logger. */
    std::shared_ptr<const context_data> context_;
};

/**
 * @brief A json_logger with a fixed call site, made by json_logger::at.
 *
 * It has the call forms of json_logger and nothing else. Each writes what the same call on the logger writes, with the
 * given call site. The JSPDLOG_* macros of jspdlog/macros.h take it in place of a json_logger. It owns a copy of the
 * logger.
 */
class located_logger : public detail::call_api<located_logger>
{
private:
    friend class detail::call_api<located_logger>;
    friend class json_logger;
    friend struct detail::logger_access;

    /** @brief Owns a logger. */
    located_logger(json_logger logger, const call_site &where) noexcept
        : logger_(std::move(logger)), where_(where)
    {
    }

    /** @brief Hands a call to the logger, with the fixed call site in place of the call site of the expression. */
    template <typename WriteMessage>
    void dispatch_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &f,
        call_site /*where*/,
        const WriteMessage &write_message
    ) const noexcept
    {
        logger_.dispatch_(lvl, ex, f, where_, write_message);
    }

    /** @brief The logger that writes. */
    json_logger logger_;
    /** @brief The call site of the lines. */
    call_site where_;
};

inline located_logger json_logger::at(const call_site &where) const noexcept
{
    static_assert(std::is_nothrow_copy_constructible_v<json_logger>, "at copies the logger and does not throw");
    return {*this, where};
}

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/**
 * @brief What the JSPDLOG_* macros of jspdlog/macros.h need from a json_logger or a located_logger, kept out of the
 * public API.
 */
struct logger_access
{
    /**
     * @brief The type a macro logs through for a logger argument of type L. Every class derived from json_logger maps
     * to json_logger, so a log that the derived class declares does not hide json_logger::log.
     */
    template <typename L>
    using macro_target = std::conditional_t<std::is_base_of_v<json_logger, L>, json_logger, L>;

    /** @brief The logger a macro logs through. It points into the logger argument, which the macro keeps alive. */
    template <typename L>
    static const macro_target<L> *pointer(const L &logger) noexcept
    {
        return std::addressof(logger);
    }

    /** @brief A std::reference_wrapper to a logger points at the logger it refers to. */
    template <typename L>
    static const macro_target<L> *pointer(const std::reference_wrapper<L> &logger) noexcept
    {
        return std::addressof(logger.get());
    }

    /** @brief Whether a call at this level reaches spdlog. */
    static bool processes(const json_logger &logger, level lvl) noexcept { return logger.processes_(lvl); }

    /** @brief The same for a located_logger, which asks its logger. */
    static bool processes(const located_logger &logger, level lvl) noexcept { return logger.logger_.processes_(lvl); }
};

} // namespace detail

} // namespace jspdlog
