/**
 * @file
 * @brief JSON-lines logging on top of spdlog, in a single header.
 *
 * A json_logger wraps an spdlog::logger so that every call made through it writes one JSON object per line, with typed
 * fields that the caller adds per call or binds to a child logger. It works with spdlog v1.x (1.12 or newer) and v2.x,
 * and keeps spdlog's sinks, levels and async support.
 *
 * @code
 * jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::stdout_color_sink_mt>());
 * logger.info({"user_id", 42}, "hello {}", "world");
 * // {"timestamp":"2026-05-13T08:00:00.000+02:00","logger":"app","level":"info","process":1234,"thread":5678,
 * //  "user_id":42,"message":"hello world"}
 * @endcode
 *
 * Field values keep their JSON type: numbers, booleans, strings and null, but also std::optional, enums, durations and
 * time points, ranges, maps, tuples and variants, nested to any depth. Your own types join in through a
 * jspdlog_serialize function next to the type, or a specialization of jspdlog::serializer. A W3C trace context, parsed
 * with parse_traceparent, is bound to a child logger with trace_fields.
 *
 * This header needs nothing but spdlog. Optional headers build on it: jspdlog/factories.h makes loggers with a
 * ready-made sink, jspdlog/testing.h keeps lines in memory for tests, and jspdlog/nlohmann.h makes nlohmann::json a
 * field value.
 *
 * A json_formatter renders the whole line from the spdlog message: the header fields, the call site when asked for, the
 * static fields of its options, the fields of the call and the message. A json_logger hands it the fields, the
 * exception of the call and the message in a payload that starts with a random token, and the formatter recognizes
 * that token. Each copy of this header in a process, an executable or a shared library that does not share its
 * symbols, has a token of its own. Any other payload, such as a message logged directly on the underlying
 * spdlog::logger, by a macro or by third-party code, is escaped into the message field. The json_options belong to a
 * sink: only its json_formatter applies them, so the payload holds the exception of a call apart from the fields, and
 * the formatter writes it under the exception keys of its options. So every line that a json_formatter writes is one
 * valid JSON object, whoever logged it, and valid UTF-8: invalid bytes in any string are replaced by U+FFFD.
 * install_json_formatter gives the same guarantee to loggers and sinks that jspdlog does not wrap. A sink that writes
 * the raw payload instead of the formatted line shows the payload protocol, which is not JSON. Logging calls do not
 * throw: a formatting error goes to the spdlog error handler, as in spdlog.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

/** @brief Major version of jspdlog. */
#define JSPDLOG_VERSION_MAJOR 0
/** @brief Minor version of jspdlog. */
#define JSPDLOG_VERSION_MINOR 7
/** @brief Patch version of jspdlog. */
#define JSPDLOG_VERSION_PATCH 0
/** @brief The version as one number, major * 10000 + minor * 100 + patch, for #if comparisons. */
#define JSPDLOG_VERSION ((JSPDLOG_VERSION_MAJOR * 10000) + (JSPDLOG_VERSION_MINOR * 100) + JSPDLOG_VERSION_PATCH)

#include <spdlog/version.h>

#if SPDLOG_VER_MAJOR >= 2
#define JSPDLOG_STD_FORMAT 0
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
#define JSPDLOG_STD_FORMAT 1
#else
#define JSPDLOG_STD_FORMAT 0
#endif
#include <spdlog/fmt/fmt.h>
#define JSPDLOG_SPDLOG_V2 0
#endif

#include <spdlog/common.h>
#include <spdlog/details/os.h>
#include <spdlog/formatter.h>
#include <spdlog/logger.h>
#include <spdlog/sinks/sink.h>

#if JSPDLOG_STD_FORMAT && !defined(__cpp_lib_format)
#error "jspdlog with SPDLOG_USE_STD_FORMAT needs a standard library with <format>"
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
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
 * @brief Called with a condition that must hold and a message. Debug builds use it to find misuse of json_writer, and
 * field keys that clash with the keys of a line, which a json_formatter checks when it writes the line. Define it
 * before including jspdlog to use your own handler, for example one that logs. With NDEBUG the default expands to
 * nothing and the condition is not evaluated. A definition that evaluates its condition in every build pays a walk over
 * the fields of every line, for each sink.
 */
#define JSPDLOG_ASSERT(cond, msg) assert((cond) && (msg))
#endif

#if (defined(__cpp_exceptions) || defined(_CPPUNWIND)) && !defined(SPDLOG_NO_EXCEPTIONS)
/** @brief 1 when the code is built with C++ exceptions, so a nested exception can be inspected, 0 otherwise. */
#define JSPDLOG_HAS_EXCEPTIONS 1
#else
#define JSPDLOG_HAS_EXCEPTIONS 0
#endif

#if defined(__cpp_rtti) || defined(__GXX_RTTI) || defined(_CPPRTTI)
/** @brief 1 when run-time type information is available, so the dynamic type of an exception can be named. */
#define JSPDLOG_HAS_RTTI 1
#else
#define JSPDLOG_HAS_RTTI 0
#endif

#ifdef __cpp_consteval
/** @brief consteval where the compiler has it, else constexpr: a compile-time check in C++20, a run-time one in C++17.
 */
#define JSPDLOG_CONSTEVAL consteval
#else
#define JSPDLOG_CONSTEVAL constexpr
#endif

#if JSPDLOG_STD_FORMAT
/** @brief What a format-string constructor is declared with: {fmt}'s own switch, or consteval for std::format. */
#define JSPDLOG_FORMAT_CONSTEVAL JSPDLOG_CONSTEVAL
#else
#define JSPDLOG_FORMAT_CONSTEVAL FMT_CONSTEVAL
#endif

// Invalid UTF-8 is always replaced. A definition of this macro is rejected, so it is not ignored without a word.
#ifdef JSPDLOG_UTF8_POLICY
#error "jspdlog: JSPDLOG_UTF8_POLICY was removed and invalid UTF-8 is always replaced; remove the definition"
#endif

#ifndef JSPDLOG_ESCAPE_LINE_SEPARATORS
/**
 * @brief When nonzero, U+2028 and U+2029 are written as JSON u2028 and u2029 escapes. They are valid in JSON but end a
 * line in JavaScript source before ES2019, which matters for consumers that embed lines in scripts. Off by default.
 * Inline functions of the header read it, so unlike JSPDLOG_ACTIVE_LEVEL it must be the same in every translation unit,
 * which the linker of MSVC and clang-cl checks.
 */
#define JSPDLOG_ESCAPE_LINE_SEPARATORS 0
#endif

#ifdef _MSC_VER
// Records the setting that inline functions of the header read in every object file, so the linker rejects object
// files that disagree (LNK2038). The two levels of macros turn the value of the setting into a string, not its name.
#define JSPDLOG_DETAIL_STRINGIZE_VALUE(x) #x
#define JSPDLOG_DETAIL_STRINGIZE(x) JSPDLOG_DETAIL_STRINGIZE_VALUE(x)
#pragma detect_mismatch("jspdlog_escape_line_separators", JSPDLOG_DETAIL_STRINGIZE(JSPDLOG_ESCAPE_LINE_SEPARATORS))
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

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief The number of levels, from trace to off. */
inline constexpr std::size_t LEVEL_COUNT = 7;
/** @brief The OpenTelemetry severity number of each level's range, from trace to off. */
inline constexpr std::array<int, LEVEL_COUNT> DEFAULT_SEVERITY_NUMBERS = {1, 5, 9, 13, 17, 21, 0};
} // namespace detail

/** @brief How the timestamp is written. */
enum class timestamp_format
{
    /** @brief RFC 3339 string with milliseconds, "2026-11-23T08:00:00.123+01:00". The default. */
    rfc3339_millis,
    /** @brief RFC 3339 string with microseconds. */
    rfc3339_micros,
    /** @brief RFC 3339 string with nanoseconds. The digits below the clock's resolution are zero. */
    rfc3339_nanos,
    /** @brief Milliseconds since the Unix epoch, as a number. time_type does not apply. */
    epoch_millis,
};

/**
 * @brief A JSON value that is already serialized, written to the line unchanged.
 *
 * Use it to log arrays or objects produced by a JSON library. jspdlog does not check the text, neither as JSON nor as
 * UTF-8, so the caller must make sure it is valid JSON in valid UTF-8. An empty value is written as null.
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
 * @brief How a wrapper such as masked holds its argument: a reference to an lvalue, and a temporary by value, moved in,
 * so a wrapper that a lazy value returns does not refer to something that is gone.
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
 * @brief Stands for a value that must not be logged: the field stays in the line with its key, so searches for the key
 * still work, and holds "[redacted]". The value is neither kept nor looked at.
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
 * @brief Stands for a text of which only the last keep_last characters may be logged: every other one is written as *.
 *
 * It counts code points, so a character of several bytes is never cut, and each byte of invalid UTF-8 counts as one
 * character. A text of keep_last characters or fewer is written whole, so keep_last must be smaller than the shortest
 * secret. The length of the text shows in the line. An lvalue is referred to and must outlive the result, which a
 * logging call needs no care for; a temporary is moved into the result. A null C string is written as null.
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
struct hex_value_of
{
    /** @brief The bytes, or a reference to them. */
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): an lvalue argument, which outlives this
    Bytes bytes;
};

/** @brief Bytes written as Base64, made by as_base64. */
template <typename Bytes>
struct base64_value_of
{
    /** @brief The bytes, or a reference to them. */
    // NOLINTNEXTLINE(cppcoreguidelines-avoid-const-or-ref-data-members): an lvalue argument, which outlives this
    Bytes bytes;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief Whether a type is a byte: std::byte, unsigned char or char. */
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
 * @brief Stands for bytes that are written as a string of lowercase hex, two digits per byte, instead of an array of
 * numbers.
 *
 * Takes any contiguous range of std::byte, unsigned char or char, such as a std::vector, a std::array, a std::span or a
 * std::string. Every element is a byte, so a char array is written whole, with its null characters. An lvalue is
 * referred to and must outlive the result, which a logging call needs no care for; a temporary is moved into the
 * result.
 *
 * @code
 * logger.debug({"frame", jspdlog::as_hex(bytes)}); // "frame":"0a1bff"
 * @endcode
 */
template <typename Bytes>
[[nodiscard]] hex_value_of<detail::held_t<Bytes>> as_hex(Bytes &&bytes)
{
    static_assert(
        detail::is_byte_range_v<std::remove_cv_t<std::remove_reference_t<Bytes>>>,
        "jspdlog: as_hex takes a contiguous range of std::byte, unsigned char or char"
    );
    return {std::forward<Bytes>(bytes)};
}

/**
 * @brief Stands for bytes that are written as a string of Base64, the standard alphabet with padding of RFC 4648. It
 * takes what as_hex takes, in the same way.
 *
 * @code
 * logger.debug({"frame", jspdlog::as_base64(bytes)}); // "frame":"Chv/"
 * @endcode
 */
template <typename Bytes>
[[nodiscard]] base64_value_of<detail::held_t<Bytes>> as_base64(Bytes &&bytes)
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
    /** @brief Bytes consumed: the sequence, or the maximal invalid subpart (at least one byte). */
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
    static constexpr unsigned NIBBLE_BITS = 4U;
    static constexpr unsigned NIBBLE_MASK = 0xFU;
    static constexpr std::size_t SEPARATOR_SIZE = 3; // U+2028 and U+2029 are E2 80 A8 and E2 80 A9.
    static constexpr unsigned SEPARATOR_LEAD = 0xE2U;
    static constexpr unsigned SEPARATOR_SECOND = 0x80U;
    static constexpr unsigned LINE_SEPARATOR_LAST = 0xA8U;
    static constexpr unsigned PARAGRAPH_SEPARATOR_LAST = 0xA9U;
    out.push_back('"');
    const char *run = s.data(); // Start of the bytes not yet copied.
    const char *const end = s.data() + s.size();
    const auto put = [&out](std::string_view text) { out.append(text.data(), text.data() + text.size()); };
    for (const char *p = run; p != end; ++p)
    {
        const unsigned c = static_cast<unsigned char>(*p);
        if (c >= FIRST_NON_ASCII)
        {
            const auto *const up = reinterpret_cast<const unsigned char *>(p);
            const utf8_step step = next_utf8(up, reinterpret_cast<const unsigned char *>(end));
            const bool separator = JSPDLOG_ESCAPE_LINE_SEPARATORS != 0 && step.valid && step.size == SEPARATOR_SIZE &&
                                   up[0] == SEPARATOR_LEAD && up[1] == SEPARATOR_SECOND &&
                                   (up[2] == LINE_SEPARATOR_LAST || up[2] == PARAGRAPH_SEPARATOR_LAST);
            if (separator)
            {
                out.append(run, p);
                put(up[2] == LINE_SEPARATOR_LAST ? std::string_view{"\\u2028"} : std::string_view{"\\u2029"});
                run = p + step.size;
            }
            else if (!step.valid)
            {
                out.append(run, p);
                put(std::string_view{"\xEF\xBF\xBD"});
                run = p + step.size;
            }
            p += step.size - 1; // Valid sequences stay in the copied run.
            continue;
        }
        if (c >= FIRST_PRINTABLE && c != '"' && c != '\\')
        {
            continue;
        }
        out.append(run, p);
        run = p + 1;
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
    out.append(run, end);
    out.push_back('"');
}

/**
 * @brief Whether a string needs more than quotes around it to become a JSON string: a control character, a quote, a
 * backslash or a byte of 0x80 or more. It can run in a constant expression, which the key type relies on.
 */
constexpr bool needs_escape(std::string_view s) noexcept
{
    constexpr unsigned FIRST_PRINTABLE = 0x20U; // Bytes below this are control characters.
    constexpr unsigned FIRST_NON_ASCII = 0x80U;
    // A loop, because std::any_of is not constexpr before C++20.
    for (const char ch : s) // NOLINT(readability-use-anyofallof)
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c < FIRST_PRINTABLE || c == '"' || c == '\\' || c >= FIRST_NON_ASCII)
        {
            return true;
        }
    }
    return false;
}

/**
 * @brief Calls f with the key as it is written between its quotes. A key that needs no escaping, the common case, is
 * passed as it is; any other is escaped into a buffer first.
 */
template <typename F>
decltype(auto) with_written_key(std::string_view key, const F &f)
{
    if (!needs_escape(key))
    {
        return f(key);
    }
    spdlog::memory_buf_t quoted;
    append_json_quoted(quoted, key);
    return f(std::string_view{quoted.data() + 1, quoted.size() - 2});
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
// A literal must cost nothing here, as its length is then known when the program is compiled. GCC and Clang work that
// out for memchr. MSVC does so only for the length of a C string, which an array that ends in a null character holds.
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
 */
template <typename K>
std::string_view key_view(K &key)
{
    if constexpr (is_char_array_v<std::remove_cv_t<K>> && std::extent_v<K> != 0)
    {
        return char_array_view(key);
    }
    else
    {
        return std::string_view(key);
    }
}

/** @brief Appends text to a buffer unchanged. The buffer can be a std::string or an spdlog memory buffer. */
template <typename Buffer>
void append(Buffer &out, std::string_view s)
{
    out.append(s.data(), s.data() + s.size());
}

/** @brief Appends an integer in decimal. */
template <typename Buffer, typename T>
void append_int(Buffer &out, T value)
{
    static_assert(std::is_integral_v<T>, "append_int: expected an integer");
#if JSPDLOG_STD_FORMAT
    std::array<char, 24> digits{}; // enough for the 20 digits and the sign of any 64-bit integer
    const auto written = [&](auto number) {
        const auto result = std::to_chars(digits.data(), digits.data() + digits.size(), number);
        out.append(digits.data(), result.ptr);
    };
    if constexpr (std::is_signed_v<T>)
    {
        written(static_cast<long long>(value));
    }
    else
    {
        written(static_cast<unsigned long long>(value));
    }
#else
    if constexpr (std::is_signed_v<T>)
    {
        const spdlog::fmt_lib::format_int text(static_cast<long long>(value));
        out.append(text.data(), text.data() + text.size());
    }
    else
    {
        const spdlog::fmt_lib::format_int text(static_cast<unsigned long long>(value));
        out.append(text.data(), text.data() + text.size());
    }
#endif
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
inline int hex_value(char c) noexcept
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
inline constexpr std::size_t SIZE_COUNT = 3;
/**
 * @brief Size of the payload up to the first byte of the fields: the token, the kind and three sizes, each of
 * SIZE_DIGITS lowercase hexadecimal digits.
 *
 * The sizes are the size of the fields, the split and the size of the exception section. The fields follow, each entry
 * starting with a comma, then the exception section and then the message as a quoted JSON string.
 *
 * The split is the number of bytes at the start of the fields that are the bound part, after which a json_formatter
 * writes the exception of the call. The bound part is the bound fields as written for this call: a field of the call
 * with the key of a bound field replaces its value there, so the split marks a position in the line, not where the
 * values came from.
 *
 * The exception section is empty for a line without the exception of a call. It is null for a std::exception_ptr that
 * holds nothing. Otherwise it is the exception and its causes, outermost first, as two JSON values for each: the type
 * as a string, then the message as a string, or null where there is none, as for what is not a std::exception. It holds
 * at most MAX_EXCEPTION_DEPTH causes after the exception, and as a whole it is not JSON.
 */
inline constexpr std::size_t PAYLOAD_HEADER_SIZE = TOKEN_SIZE + 1 + (SIZE_COUNT * SIZE_DIGITS);
/** @brief Payload kind: a line without a message. */
inline constexpr char KIND_FIELDS = 'G';
/** @brief Payload kind: a line with a message. */
inline constexpr char KIND_MESSAGE = 'N';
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
 * @brief Returns the token shared by every json_logger and json_formatter of one copy of this header: of the program,
 * or of an executable and of each shared library on its own where the platform does not merge them.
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
 * belongs to the shared object that registered it: glibc removes it when dlclose unloads that object, so a later fork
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
 * @brief The offset just past the JSON value that starts at at, including white space around it, which raw JSON may
 * have. npos when there is no value or it is not closed.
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
        const std::size_t end = std::min(text.find_first_of(",}]", at), text.size());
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
 * False at the end, or when the text is not what jspdlog writes. text is then left as it was, so the caller can tell
 * the two apart and copy the rest unchanged.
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
 * @brief Takes the next value of an exception section, a string or null, from the front of section. Empty when section
 * holds neither there.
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

/** @brief Whether the text is an exception section of a payload, as PAYLOAD_HEADER_SIZE describes it. */
inline bool is_exception_section(std::string_view section) noexcept
{
    if (section.empty() || section == "null")
    {
        return true;
    }
    for (int pair = 0; pair <= MAX_EXCEPTION_DEPTH; ++pair)
    {
        const std::string_view type = take_section_value(section);
        if (type.empty() || type.front() != '"' || take_section_value(section).empty())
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
     * @brief Whether the payload is not ours only because of its token: it has the form of a token and every other part
     * of the protocol, which ordinary text practically never does. A json_logger of another copy of this header wrote
     * it. The other members are empty then.
     */
    bool other_token = false;
    /** @brief The fields, each entry starting with a comma. May be empty. */
    std::string_view fields;
    /** @brief The size of the bound part at the start of the fields, after which the exception goes. */
    std::size_t split = 0;
    /** @brief The exception section, empty when the line has no exception of a call. */
    std::string_view exception;
    /** @brief The message as a quoted JSON string, or empty when the line has no message. */
    std::string_view message;
};

/**
 * @brief Splits a payload into its parts, or reports that it is not a payload of this process.
 *
 * Anything that does not match the protocol exactly is reported as foreign, so a damaged payload ends up escaped in the
 * message instead of breaking the line.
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
    const char kind = p[TOKEN_SIZE];
    std::array<std::size_t, SIZE_COUNT> sizes{};
    for (std::size_t i = 0; i < SIZE_COUNT * SIZE_DIGITS; ++i)
    {
        const int d = hex_value(p[TOKEN_SIZE + 1 + i]);
        if (d < 0)
        {
            return {};
        }
        std::size_t &size = sizes[i / SIZE_DIGITS];
        size = (size << NIBBLE_BITS) | static_cast<std::size_t>(d);
    }
    const auto [fields_size, split, exception_size] = sizes;
    const std::string_view rest = p.substr(PAYLOAD_HEADER_SIZE);
    // Compared one at a time, so that two large sizes cannot overflow.
    if (fields_size > rest.size() || exception_size > rest.size() - fields_size || split > fields_size)
    {
        return {};
    }
    const std::string_view fields = rest.substr(0, fields_size);
    const std::string_view exception = rest.substr(fields_size, exception_size);
    const std::string_view message = rest.substr(fields_size + exception_size);
    const bool kind_ok = (kind == KIND_FIELDS && message.empty()) || (kind == KIND_MESSAGE && !message.empty());
    const bool fields_ok = fields.empty() || fields.front() == ',';
    const bool message_ok = message.empty() || (message.size() >= 2 && message.front() == '"' && message.back() == '"');
    if (!kind_ok || !fields_ok || !message_ok || !is_exception_section(exception))
    {
        return {};
    }
    if (!own)
    {
        parsed_payload other;
        other.other_token = true;
        return other;
    }
    return {true, false, fields, split, exception, message};
}

/**
 * @brief Whether the key of a top-level field is one of the reserved keys, or is the exception key, which is the error
 * key of a line with the exception of an exception call and empty otherwise. The keys are quoted like those of the
 * text.
 */
inline bool
clashes(std::string_view fields, const std::vector<std::string> &reserved, std::string_view exception_key) noexcept
{
    field_entry entry;
    while (next_field(fields, entry))
    {
        if (entry.key == exception_key || std::find(reserved.begin(), reserved.end(), entry.key) != reserved.end())
        {
            return true;
        }
    }
    return false;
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
 * @brief Appends the start of a payload: the token, the kind, the sizes, the fields that write_fields appends and the
 * exception section that write_exception appends. The caller then appends the message. Used by json_logger and by the
 * error handler, so both write the same protocol.
 *
 * write_fields returns where the bound part of the fields ends, as a size of the buffer.
 */
template <typename WriteFields, typename WriteException>
void write_payload(
    spdlog::memory_buf_t &out,
    const payload_token &token,
    char kind,
    const WriteFields &write_fields,
    const WriteException &write_exception
)
{
    append(out, std::string_view{token.data(), token.size()});
    out.push_back(kind);
    const std::size_t sizes_at = out.size();
    for (std::size_t i = 0; i < SIZE_COUNT; ++i)
    {
        append(out, std::string_view{"00000000", SIZE_DIGITS});
    }
    const std::size_t fields_at = out.size();
    const std::size_t bound_end = write_fields(out);
    const std::size_t fields_end = out.size();
    write_exception(out);
    patch_hex_size(out, sizes_at, fields_end - fields_at);
    patch_hex_size(out, sizes_at + SIZE_DIGITS, bound_end - fields_at);
    patch_hex_size(out, sizes_at + (2 * SIZE_DIGITS), out.size() - fields_end);
}

/**
 * @brief Hands spdlog the function that writes a line's fields and message.
 *
 * json_logger logs it with the format string "{}", so the user's message is formatted while spdlog formats the line.
 * An exception thrown by a user formatter then reaches the logger's error handler, as it would for a plain spdlog call,
 * and the logging call does not throw.
 */
template <typename Write>
struct deferred_payload
{
    /** @brief Appends the fields and message to a buffer. */
    const Write *write;
};

} // namespace detail
} // namespace jspdlog

#if JSPDLOG_STD_FORMAT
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
 * @brief Fills out for a second since the Unix epoch, in local time or UTC. Returns false when the year is outside 0000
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
    out.append(text.data(), text.data() + digits);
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

/**
 * @brief Called by a key that needs escaping. It is not a constant expression, so in C++20 the key does not compile;
 * in C++17 the key is checked when it is created and this throws std::invalid_argument.
 */
[[noreturn]] inline void key_needs_escape()
{
#if JSPDLOG_HAS_EXCEPTIONS
    throw std::invalid_argument(
        "jspdlog: a key needs escaping: it holds a control character, a quote, a backslash or "
        "a byte of 0x80 or more"
    );
#else
    std::abort();
#endif
}

struct key_access;
} // namespace detail

/**
 * @brief A field key checked when the program is compiled, so inserting it copies the key between quotes without a
 * scan. A key with a control character, a quote, a backslash or a byte of 0x80 or more does not compile in C++20; in
 * C++17 the check runs when the key is created and throws std::invalid_argument. Build one with the _key literal or
 * with key{"name"}.
 *
 * @code
 * using namespace jspdlog::literals;
 * logger.info({"user_id"_key, 42}, "logged in");
 * @endcode
 */
class key
{
public:
    /** @brief Checks a string literal. Explicit, so that a plain literal stays a std::string_view. */
    template <std::size_t N>
    explicit JSPDLOG_CONSTEVAL key(const char (&s)[N])
        : text_(s, N - 1)
    {
        check_();
    }

    /**
     * @brief A writable char array is not a key: its contents can change after the check and its size counts every
     * byte, not the text. Pass its text as a std::string_view key instead.
     */
    template <std::size_t N>
    explicit key(char (&s)[N]) = delete;

    /** @brief The key text. */
    [[nodiscard]] constexpr std::string_view view() const noexcept { return text_; }

    /** @brief Lets a key go wherever a string key is taken. */
    // Implicit on purpose: a key is a string key that is known to need no escaping.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    constexpr operator std::string_view() const noexcept { return text_; }

private:
    friend struct detail::key_access;

    /** @brief Checks the text of a literal operator. */
    JSPDLOG_CONSTEVAL key(const char *s, std::size_t n)
        : text_(s, n)
    {
        check_();
    }

    /** @brief Fails to compile, or throws, when the key needs escaping. */
    constexpr void check_() const
    {
        if (detail::needs_escape(text_))
        {
            detail::key_needs_escape();
        }
    }

    /** @brief The key text. */
    std::string_view text_;
};

namespace detail
{
/** @brief Gives the literal operator the private constructor of key. */
struct key_access
{
    /** @brief Creates a key from the characters of a user-defined literal. */
    static JSPDLOG_CONSTEVAL key make(const char *s, std::size_t n) { return {s, n}; }
};
} // namespace detail

namespace literals
{
/** @brief "user_id"_key is a key checked when the program is compiled. */
JSPDLOG_CONSTEVAL key operator""_key(const char *s, std::size_t n)
{
    return detail::key_access::make(s, n);
}
} // namespace literals

namespace detail
{
/**
 * @brief Where a json_writer appends: a std::string, or spdlog's own memory buffer when json_logger writes a line.
 *
 * json_logger writes per-call values straight into spdlog's buffer, with no intermediate string and one copy fewer per
 * value. Each append branches on which target is set; both are written the same way, so the output is identical.
 */
class output_ref
{
public:
    /** @brief Appends to a string. */
    explicit output_ref(std::string &s) noexcept
        : string_(&s)
    {
    }
    /** @brief Appends to a buffer. */
    explicit output_ref(
        spdlog::memory_buf_t &b, int /*tag: tells the buffer from the string when they are one type*/
    ) noexcept
        : buffer_(&b)
    {
    }
    /** @brief Appends one character. */
    void push_back(char c)
    {
        if (buffer_ != nullptr)
        {
            buffer_->push_back(c);
        }
        else
        {
            string_->push_back(c);
        }
    }
    /** @brief Appends the characters in [first, last). */
    void append(const char *first, const char *last)
    {
        if (buffer_ != nullptr)
        {
            buffer_->append(first, last);
        }
        else
        {
            string_->append(first, last);
        }
    }

private:
    /** @brief The string, or null when writing to a buffer. */
    std::string *string_ = nullptr;
    /** @brief The buffer, or null when writing to a string. */
    spdlog::memory_buf_t *buffer_ = nullptr;
};
} // namespace detail

/**
 * @brief Specialize to give a type you do not own a JSON form. The primary template has no write member.
 *
 * Use it for types from other libraries or the standard library. For your own types, a jspdlog_serialize function next
 * to the type is shorter. The second parameter lets one specialization cover a family of types.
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
 * @brief Writes one JSON value into a buffer. Used by fields for every value and passed to user serializers.
 *
 * value writes anything that has a JSON form:
 *
 * - bool, integers, floating-point numbers (NaN and infinity are null), nullptr and a null C string (null), std::string
 *   and anything that converts to std::string_view, char (a one-character string), raw_json and fields.
 * - What redacted and masked return: a string that hides all or most of a sensitive value.
 * - What as_hex and as_base64 return: the bytes as a string, instead of an array of numbers.
 * - std::filesystem::path: the UTF-8 string that u8string gives.
 * - std::optional (the value, or null when empty), std::variant (the active alternative, null when valueless) and
 *   std::monostate (null).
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
 * - Exceptions (anything derived from std::exception) and std::exception_ptr: an object with the type name under type,
 * the message under message and the nested causes as a chain under cause. A null std::exception_ptr is null. The
 * json_options of a sink name the members of the exception passed first to a logging call, not those of a value.
 * - Your own types, through jspdlog_serialize or serializer. They win over the exception form.
 *
 * Everything is recursive, so a std::map of std::optional of std::vector of your own type works. Wide characters,
 * pointers other than C strings and types without a JSON form are rejected at compile time.
 *
 * Commas are inserted automatically. Inside an object call key before each value, inside an array call value for each
 * element. A serializer must write exactly one value. The writer does not validate structure in release builds, like
 * raw_json; debug builds check what is cheap to check through JSPDLOG_ASSERT.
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
    explicit json_writer(std::string &out) noexcept
        : out_(out)
    {
    }

    /** @brief Writes any supported value, including containers and types with a serializer. */
    template <typename T>
    void value(const T &v);

    /** @brief Writes pre-serialized JSON unchanged, or null when it is empty. */
    void raw(std::string_view json) { scalar_(json.empty() ? std::string_view{"null"} : json); }

    /** @brief Opens an object. Call key and value alternately, then end_object. */
    void begin_object() { open_('{'); }
    /** @brief Writes a key inside an object. The next call must write its value. */
    void key(std::string_view k)
    {
        JSPDLOG_ASSERT(depth_ > 0 && !after_key_, "jspdlog: key outside a container, or two keys in a row");
        separate_();
        detail::append_json_quoted(out_, k);
        out_.push_back(':');
        after_key_ = true;
    }
    /** @brief Writes a char array key, which ends at its first null character or at its end. */
    template <std::size_t N>
    void key(const char (&k)[N])
    {
        key(detail::char_array_view(k));
    }
    /** @brief Closes the innermost object. */
    void end_object() { close_('}'); }
    /** @brief Opens an array. Call value for each element, then end_array. */
    void begin_array() { open_('['); }
    /** @brief Closes the innermost array. */
    void end_array() { close_(']'); }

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

    /** @brief Creates a writer that appends to spdlog's buffer. Used by json_logger through writer_access. */
    json_writer(spdlog::memory_buf_t &out, int tag) noexcept
        : out_(out, tag)
    {
    }

    /** @brief Writes a comma when a value precedes this one in the same container. */
    void separate_()
    {
        JSPDLOG_ASSERT(!need_comma_ || depth_ > 0, "jspdlog: a serializer wrote more than one value");
        if (need_comma_)
        {
            out_.push_back(',');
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
        detail::append(out_, text);
        done_();
    }

    /** @brief Writes a quoted, escaped string. */
    void string_(std::string_view text)
    {
        separate_();
        detail::append_json_quoted(out_, text);
        done_();
    }

    /** @brief Writes an integer in decimal. */
    template <typename T>
    void integer_(T number)
    {
        separate_();
        detail::append_int(out_, number);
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
        if (std::string_view{text.data(), text.size()}.find_first_of(".eE") == std::string_view::npos)
        {
            detail::append(text, ".0");
        }
        scalar_(std::string_view{text.data(), text.size()});
    }

    /** @brief Writes a time in UTC as an RFC 3339 string with milliseconds. The year of parts is 0 to 9999. */
    void utc_time_(const detail::broken_down &parts, long long milliseconds)
    {
        separate_();
        out_.push_back('"');
        detail::append_date_time(out_, parts);
        out_.push_back('.');
        detail::append_digits(out_, milliseconds, 3);
        out_.push_back('Z');
        out_.push_back('"');
        done_();
    }

    /** @brief Opens an object or an array. */
    void open_(char bracket)
    {
        separate_();
        out_.push_back(bracket);
        ++depth_;
        need_comma_ = false;
        after_key_ = false;
    }

    /** @brief Closes an object or an array. */
    void close_(char bracket)
    {
        JSPDLOG_ASSERT(depth_ > 0 && !after_key_, "jspdlog: closing without an open container, or after a key");
        --depth_;
        out_.push_back(bracket);
        done_();
    }

    /** @brief Whether exactly one value was written and nothing is left open. */
    [[nodiscard]] bool complete_() const noexcept { return depth_ == 0 && !after_key_ && need_comma_; }

    /** @brief The string or buffer written to. */
    detail::output_ref out_;
    /** @brief Whether the next value or key needs a comma before it. */
    bool need_comma_ = false;
    /** @brief The number of open objects and arrays. Stored in every build, so the layout does not depend on NDEBUG. */
    int depth_ = 0;
    /** @brief Whether a key was written and its value is still missing. */
    bool after_key_ = false;
};

/**
 * @brief Typed key/value fields for a log line, serialized when they are inserted.
 *
 * Pass them per call, usually as a braced list such as {"user_id", 42, "ok", true}, or bind them to a child logger with
 * json_logger::with. Values keep their JSON type, so numbers and booleans stay filterable as such. Fields keep the
 * order in which their keys were first inserted. Inserting a key that exists replaces its value and keeps its position,
 * and when two sets are merged the right-hand side wins.
 *
 * Keys are compared as they are written: two keys that differ only in invalid UTF-8, which is replaced, are one key.
 *
 * Fields are meant to be small: a lookup scans the keys, which beats a map for the handful of keys a log line carries.
 * The serialized text of all fields lives in one string, so building a set costs two allocations however many fields
 * it has, and a few more for keys that need escaping. A braced list passed to a logging call is not a fields object: it
 * is serialized only when the line is written.
 *
 * A reserved key of a sink, such as its message key, or its error key in a line with the exception of an exception
 * call, produces a duplicate key in the line. Avoiding that is up to the caller: reserved_keys lists the keys, and
 * debug builds check them through JSPDLOG_ASSERT when a line is written.
 */
class fields
{
public:
    /** @brief Creates an empty set. Add fields with insert or merge. */
    fields() = default;

    /**
     * @brief Creates fields from alternating keys and values. Keys may be anything convertible to std::string_view.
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
     * @brief Inserts any value that has a JSON form: see json_writer for the list. The key is copied at once, so it may
     * be a temporary; a key that exists gets the new value at its old position.
     *
     * A type without a JSON form, a wide character and a pointer other than a C string are rejected at compile time.
     * Give your own types a form with jspdlog_serialize or a specialization of serializer. Throws std::length_error
     * when the fields would exceed 4 GiB.
     */
    template <typename T>
    void insert(std::string_view key, const T &value)
    {
        detail::with_written_key(key, [&](std::string_view written) { put_value_(written, value); });
    }

    /**
     * @brief Inserts under a char array key, which ends at its first null character or at its end, so a buffer that
     * holds no null character is not read past.
     */
    template <std::size_t N, typename T>
    void insert(const char (&key)[N], const T &value)
    {
        insert(detail::char_array_view(key), value);
    }

    /** @brief Inserts a value under a key that was checked when the program was compiled, so the key is not scanned. */
    template <typename T>
    void insert(const jspdlog::key &k, const T &value)
    {
        put_value_(k.view(), value);
    }

    /**
     * @brief Adds every field of other. Where both have a key, the value from other wins and the key keeps its
     * position.
     */
    void merge(const fields &other)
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

    /** @brief Returns the merge of both sets. Where both have a key, the value from rhs wins. */
    friend fields operator+(fields lhs, const fields &rhs)
    {
        lhs.merge(rhs);
        return lhs;
    }

    /** @brief Whether there are no fields. */
    [[nodiscard]] bool empty() const noexcept { return entries_.empty(); }
    /** @brief The number of distinct keys. */
    [[nodiscard]] std::size_t size() const noexcept { return entries_.size(); }
    /** @brief Whether a key is present, compared as it is written. */
    [[nodiscard]] bool contains(std::string_view key) const
    {
        return detail::with_written_key(key, [this](std::string_view written) {
            return index_of_(written) != entries_.size();
        });
    }
    /** @brief Whether a char array key is present. It ends at its first null character or at its end. */
    template <std::size_t N>
    [[nodiscard]] bool contains(const char (&key)[N]) const
    {
        return contains(detail::char_array_view(key));
    }
    /**
     * @brief Whether a key is present, given as it is written between its quotes, as reserved_keys gives keys. The key
     * is compared as it is, not escaped again, so this answers for every key of reserved_keys.
     */
    [[nodiscard]] bool contains_written(std::string_view written) const noexcept
    {
        return index_of_(written) != entries_.size();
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
        /** @brief Size of the key as it is written, without its quotes. It follows the comma and the opening quote. */
        std::uint32_t key_size;
    };

    /** @brief Cuts text_ back to the size it had, unless released, so a field that fails half-written leaves no trace.
     */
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
        // A jspdlog::key was checked when it was created, so it is not scanned again.
        if constexpr (std::is_same_v<std::remove_cv_t<std::remove_reference_t<K>>, jspdlog::key>)
        {
            put_value_(text, std::forward<V>(value));
        }
        else
        {
            detail::with_written_key(text, [&](std::string_view written) {
                put_value_(written, std::forward<V>(value));
            });
        }
        if constexpr (sizeof...(Rest) > 0)
        {
            insert_pairs_(std::forward<Rest>(rest)...);
        }
    }

    /** @brief The key of an entry as it is written, without its quotes. */
    [[nodiscard]] std::string_view key_of_(const entry &e) const noexcept
    {
        return {text_.data() + e.begin + 2, e.key_size};
    }

    /** @brief The text of an entry: a comma, the quoted key, a colon and the value. */
    [[nodiscard]] std::string_view text_of_(std::size_t i) const noexcept
    {
        return {text_.data() + entries_[i].begin, entries_[i].size};
    }

    /** @brief The index of the entry with this written key, or the number of entries when there is none. */
    [[nodiscard]] std::size_t index_of_(std::string_view written) const noexcept
    {
        for (std::size_t i = 0; i < entries_.size(); ++i)
        {
            if (key_of_(entries_[i]) == written)
            {
                return i;
            }
        }
        return entries_.size();
    }

#ifdef _MSC_VER
// A serializer that always throws makes the code after the call unreachable in this function, which C4702 reports.
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
    /**
     * @brief Writes a comma, the quoted key, a colon and the value to a string. The key is given as it is written, so
     * it is copied unscanned.
     */
    template <typename T>
    static void write_field_(std::string &out, std::string_view written, const T &value)
    {
        out.push_back(',');
        out.push_back('"');
        out.append(written.data(), written.size());
        out.push_back('"');
        out.push_back(':');
        json_writer w(out);
        w.value(value);
        JSPDLOG_ASSERT(w.complete_(), "jspdlog: a serializer left an object or array open, or wrote no value");
    }
#ifdef _MSC_VER
#pragma warning(pop)
#endif

    /** @brief Stores a field from a value under a written key. A key that exists keeps its position. */
    template <typename T>
    void put_value_(std::string_view written, const T &value)
    {
        const std::size_t i = index_of_(written);
        if (i != entries_.size())
        {
            std::string text;
            write_field_(text, written, value);
            replace_(i, text);
            return;
        }
        truncate_guard guard(text_);
        const std::size_t begin = text_.size();
        write_field_(text_, written, value);
        add_entry_(begin, written.size());
        guard.release();
    }

    /** @brief Stores a field whose text is ready. A key that exists keeps its position. */
    void put_text_(std::string_view written, std::string_view text)
    {
        const std::size_t i = index_of_(written);
        if (i != entries_.size())
        {
            replace_(i, text);
            return;
        }
        truncate_guard guard(text_);
        const std::size_t begin = text_.size();
        text_.append(text.data(), text.size());
        add_entry_(begin, written.size());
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
 * @brief Whether a type is a path like std::filesystem::path: a range of itself with a u8string function. This does not
 * need the header of std::filesystem.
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
        w.scalar_(f.to_json()); // a copy: the writer may append to the string that holds the text of f
    }
    /** @brief Whether exactly one value was written and nothing is left open. */
    static bool complete(const json_writer &w) noexcept { return w.complete_(); }
    /** @brief Creates a writer that appends to spdlog's buffer. */
    static json_writer to_buffer(spdlog::memory_buf_t &out) noexcept { return {out, 0}; }
    /** @brief Appends the keys of fields as they are written, in their order. */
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
    if constexpr (std::is_signed_v<T>)
    {
        if (a < 0)
        {
            return a < std::numeric_limits<T>::min() / factor ? std::numeric_limits<T>::min() : a * factor;
        }
    }
    return a > std::numeric_limits<T>::max() / factor ? std::numeric_limits<T>::max() : a * factor;
}

/** @brief Whether an enum has a formatter, as opposed to {fmt} 9 formatting every unscoped enum as an int. */
template <typename E>
inline constexpr bool enum_has_formatter_v = std::is_default_constructible_v<spdlog::fmt_lib::formatter<E, char>>;

/** @brief Detects format_as for an enum by overload resolution, like serialize_adl does for jspdlog_serialize. */
namespace format_as_adl
{
/** @brief Chosen when format_as(E) is found; its type is what format_as returns. */
template <typename E>
auto detect(int) -> decltype(format_as(std::declval<E>()));
/** @brief Chosen otherwise. */
template <typename E>
void detect(...);
} // namespace format_as_adl

#if FMT_VERSION >= 100000
/** @brief What format_as returns for an enum, or void when there is none. */
template <typename E>
using format_as_result_t = decltype(format_as_adl::detect<E>(0));
#else
/** @brief void: {fmt} 9 has no format_as. */
template <typename E>
using format_as_result_t = void;
#endif

/**
 * @brief Writes an enum as its name when {fmt} has a formatter or format_as for it, otherwise as its number. A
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
 * @brief Writes a duration in milliseconds: an integer when the representation is an integer and a tick is a whole
 * number of milliseconds, a floating-point number otherwise. The JSON type depends on the C++ type only. A huge integer
 * duration stops at the limits of long long instead of wrapping.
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
inline constexpr long long MAX_TIME_POINT_MS = std::numeric_limits<long long>::max() / 2;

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
 * @brief Writes a time point as an RFC 3339 UTC string with milliseconds, rounded toward negative infinity, so times
 * before 1970 get 0 to 999 milliseconds. Years outside 0000 to 9999 cannot be written in RFC 3339 and become null.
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

/** @brief The bytes of the character of text that starts at at: a code point, or one byte of invalid UTF-8. */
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

/** @brief Writes text as a string with every character but the last keep_last replaced by *. */
inline void write_masked(json_writer &w, std::string_view text, std::size_t keep_last)
{
    std::size_t characters = 0;
    for (std::size_t at = 0; at < text.size(); at += masked_character_size(text, at))
    {
        ++characters;
    }
    spdlog::memory_buf_t out;
    std::size_t at = 0;
    for (std::size_t hidden = characters > keep_last ? characters - keep_last : 0; hidden > 0; --hidden)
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

/** @brief Whether a type is a hex_value_of or a base64_value_of. */
template <typename T>
inline constexpr bool is_hex_value_v = false;
template <typename Bytes>
inline constexpr bool is_hex_value_v<hex_value_of<Bytes>> = true;
template <typename T>
inline constexpr bool is_base64_value_v = false;
template <typename Bytes>
inline constexpr bool is_base64_value_v<base64_value_of<Bytes>> = true;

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
        const std::size_t count = std::min(size - at, GROUP);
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
 * @brief Writes a path, a range of paths with u8string, such as std::filesystem::path, as the UTF-8 string that
 * u8string gives. u8string can throw for a path that has no UTF-8 form, as on Windows.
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
 * @brief Makes a type name the same on every compiler and standard library: no class or struct keyword, no libc++
 * inline namespace, and for the type that std::throw_with_nested throws, the user's type instead of the library's
 * wrapper template, such as std::_Nested_exception of T on libstdc++ and MSVC. A name that does not look like such a
 * wrapper stays as it is.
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
#if JSPDLOG_HAS_RTTI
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

/**
 * @brief Calls visit(type, message) for ex and then for each nested cause, outermost first, with at most
 * MAX_EXCEPTION_DEPTH causes. The message is an optional that is empty for a cause that is not a std::exception, of
 * which only that is known, and which ends the chain.
 *
 * A std::nested_exception that holds no cause, such as one thrown by std::throw_with_nested outside a handler, ends the
 * chain: std::rethrow_if_nested would call std::terminate for it.
 */
template <typename Visit>
// NOLINTNEXTLINE(misc-no-recursion): the recursion stops at MAX_EXCEPTION_DEPTH
void visit_exception_chain(const std::exception &ex, const Visit &visit, int depth = 0)
{
    const std::string type = exception_type_name(ex);
    const char *what = ex.what();
    visit(std::string_view{type}, std::optional<std::string_view>{what != nullptr ? what : ""});
#if JSPDLOG_HAS_EXCEPTIONS && JSPDLOG_HAS_RTTI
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
            visit(UNKNOWN_EXCEPTION_TYPE, std::optional<std::string_view>{});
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
#if JSPDLOG_HAS_EXCEPTIONS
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
#else
    (void)p;
#endif
    visit(UNKNOWN_EXCEPTION_TYPE, std::optional<std::string_view>{});
}

/**
 * @brief Writes an exception value: an object with the type and the message, and each cause as an object under cause in
 * the one it caused. chain(visit) calls visit for the exception and its causes, as visit_exception_chain does.
 */
template <typename Chain>
void write_exception_object(json_writer &w, const Chain &chain)
{
    int open = 0;
    chain([&](std::string_view type, const std::optional<std::string_view> &message) {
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

/**
 * @brief Whether write_value has a branch for the type, that is, whether it has a JSON form. Mirrors the branches of
 * write_value, so a type is lazy exactly when none of them takes it.
 */
template <typename T>
inline constexpr bool has_json_form_v =
    std::is_arithmetic_v<T> || std::is_enum_v<T> || std::is_pointer_v<T> || is_char_array_v<T> ||
    std::is_same_v<T, std::nullptr_t> || std::is_same_v<T, std::monostate> || std::is_same_v<T, raw_json> ||
    std::is_same_v<T, fields> || std::is_same_v<T, redacted_value> || is_masked_value_v<T> || is_hex_value_v<T> ||
    is_base64_value_v<T> || is_path_v<T> || has_serializer_v<T> || has_adl_serialize_v<T> ||
    std::is_base_of_v<std::exception, T> || std::is_same_v<T, std::exception_ptr> ||
    std::is_convertible_v<const T &, std::string_view> || is_optional_v<T> || is_variant_v<T> || is_duration_v<T> ||
    is_time_point_v<T> || is_tuple_like_v<T> || is_string_keyed_map_v<T> || is_range_v<T>;

/**
 * @brief Whether a value is lazy: a callable that takes no arguments and has no JSON form of its own. It is run when
 * the line is written, and what it returns is written as the value.
 */
template <typename T>
inline constexpr bool is_lazy_value_v = std::is_class_v<T> && std::is_invocable_v<const T &> && !has_json_form_v<T>;

/**
 * @brief Writes any value that has a JSON form. The order matters: built-in scalars first and not overridable, then the
 * customization points, then the categories of the standard library, so a user type that is also a range can choose its
 * own form.
 */
template <typename T>
void write_value(json_writer &w, const T &v)
{
    using value_type = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (std::is_same_v<value_type, std::nullptr_t> || std::is_same_v<value_type, std::monostate>)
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
        // A number on every {fmt}: {fmt} 10 and newer have a formatter for it, the only standard enum with one, which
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
void json_writer::value(const T &v)
{
    detail::write_value(*this, v);
}

/**
 * @brief Settings of a sink's output. Every key here is applied by the json_formatter of the sink, and checked for
 * duplicates when the formatter is created.
 *
 * The key members control the header fields, which always appear in this order: timestamp, logger, level, severity,
 * process, thread, source. They are followed by the static_fields, the fields and then the message. A string renames a
 * field and an empty optional leaves it out. Keys are escaped, so any text is safe. With every optional field left out
 * and no static fields, a line holds only the fields and the message.
 */
struct json_options
{
    /** @brief Key of the timestamp, written as chosen by timestamp_style. */
    std::optional<std::string> timestamp_key = std::string{"timestamp"};
    /** @brief Key of the logger name. */
    std::optional<std::string> logger_key = std::string{"logger"};
    /** @brief Key of the level name, as spdlog spells it (for example warning) unless level_names says otherwise. */
    std::optional<std::string> level_key = std::string{"level"};
    /**
     * @brief Names written under level_key, indexed by level from trace to off. An empty optional uses spdlog's names,
     * including names set with SPDLOG_LEVEL_NAMES.
     */
    std::optional<std::array<std::string, detail::LEVEL_COUNT>> level_names;
    /** @brief Key of a numeric severity, written right after the level. Off by default. */
    std::optional<std::string> severity_key;
    /**
     * @brief The numbers written under severity_key, indexed like level_names. The default is the OpenTelemetry
     * severity number of each level's range: TRACE 1, DEBUG 5, INFO 9, WARN 13, ERROR 17, FATAL 21; off is 0.
     */
    std::array<int, detail::LEVEL_COUNT> severity_numbers = detail::DEFAULT_SEVERITY_NUMBERS;
    /** @brief Key of the process id, written as a number. */
    std::optional<std::string> process_key = std::string{"process"};
    /** @brief Key of the thread id, written as a number. */
    std::optional<std::string> thread_key = std::string{"thread"};
    /**
     * @brief Key of the call site, written as an object with the file (the base name), line and function. Off by
     * default. json_logger calls record their call site. Lines without one, such as those logged through a plain spdlog
     * macro without source information, have no such field. With source_flat, setting it only switches the call site
     * on and its text is not used.
     */
    std::optional<std::string> source_key;
    /** @brief Key of the file inside the call site object, or of the top-level field when source_flat is set. */
    std::string source_file_key = "file";
    /** @brief Key of the line inside the call site object, or of the top-level field when source_flat is set. */
    std::string source_line_key = "line";
    /** @brief Key of the function inside the call site object, or of the top-level field when source_flat is set. */
    std::string source_function_key = "function";
    /**
     * @brief Write the call site as three fields of the line itself, under source_file_key, source_line_key and
     * source_function_key, instead of an object under source_key. Schemas such as ECS and OpenTelemetry want that.
     */
    bool source_flat = false;
    /** @brief Key of the message. It is not optional, because a message from outside jspdlog needs a place to go. */
    std::string message_key = "message";
    /**
     * @brief Key of the exception passed first to a logging call. In a line with such an exception it is a reserved key
     * too, so a field must not have it there: see reserved_keys.
     */
    std::string error_key = "error";
    /**
     * @brief Key of the type name inside the exception object of an exception passed first to a logging call. An
     * exception that is a field value has the key type.
     */
    std::string error_type_key = "type";
    /** @brief Key of the message inside that exception object. A field value has the key message. */
    std::string error_message_key = "message";
    /**
     * @brief Key of the nested cause inside that exception object, itself an exception object. A field value has the
     * key cause.
     */
    std::string error_cause_key = "cause";

    /**
     * @brief How the timestamp is written. An RFC 3339 string cannot hold a year outside 0000 to 9999, so such a
     * timestamp is null.
     */
    timestamp_format timestamp_style = timestamp_format::rfc3339_millis;

    /**
     * @brief Local time with its UTC offset, or UTC ending in Z. A time that the C library cannot give in local time is
     * written in UTC. Does not apply to epoch_millis.
     */
    spdlog::pattern_time_type time_type = spdlog::pattern_time_type::local;

    /**
     * @brief Line terminator. An empty optional keeps spdlog's platform default, which is CR LF on Windows. Set a
     * single LF for portable JSON-lines files, or an empty string for sinks that frame messages themselves.
     */
    std::optional<std::string> eol;

    /**
     * @brief Fields that the formatter writes in every line, after the header fields: also in lines of loggers that
     * jspdlog does not wrap and in error reports made with these options.
     *
     * Use them for what belongs to the deployment and not to a request, such as ecs.version, service.name or host.name.
     * Their keys are reserved keys, so a field of a line must not repeat one, and none may be a header, source, message
     * or error key.
     *
     * @code
     * auto options = jspdlog::presets::ecs();
     * options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
     * @endcode
     */
    fields static_fields;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/** @brief Reports two options that give the same key: throws std::invalid_argument, or aborts without exceptions. */
[[noreturn]] inline void duplicate_option_key(const std::string &key)
{
#if JSPDLOG_HAS_EXCEPTIONS
    throw std::invalid_argument("jspdlog: json_options key \"" + key + "\" is used twice");
#else
    static_cast<void>(key);
    std::abort();
#endif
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
 * @brief Rejects options that would write a key twice: among the keys of the line, those of the static fields included,
 * inside the call site object and inside an exception object.
 *
 * The keys of the options are compared as given, before escaping, and with those of the static fields as written. Level
 * names, severity numbers and the line terminator may be anything. The static fields have distinct keys of their own,
 * as every fields object does.
 */
inline void validate(const json_options &o)
{
    const auto enabled = [](const std::optional<std::string> &key) { return key ? &*key : nullptr; };
    const bool flat = o.source_key && o.source_flat;
    const bool object = o.source_key && !o.source_flat;
    const std::initializer_list<const std::string *> line = {
        enabled(o.timestamp_key),
        enabled(o.logger_key),
        enabled(o.level_key),
        enabled(o.severity_key),
        enabled(o.process_key),
        enabled(o.thread_key),
        object ? &*o.source_key : nullptr,
        flat ? &o.source_file_key : nullptr,
        flat ? &o.source_line_key : nullptr,
        flat ? &o.source_function_key : nullptr,
        &o.message_key,
        &o.error_key,
    };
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
        require_distinct({&o.source_file_key, &o.source_line_key, &o.source_function_key});
    }
    require_distinct({&o.error_type_key, &o.error_message_key, &o.error_cause_key});
}

} // namespace detail

/**
 * @brief The keys a field must not have in a line of a sink with these options, as they are written, in the order of
 * the line: the enabled header keys, the source key or the three call site keys with source_flat, the keys of the
 * static fields and the message key.
 *
 * Written means as in the line, between the quotes: a key with a quote, a backslash, a control character or invalid
 * UTF-8 differs from the text that was given, and every other key is the given text. Check them with
 * fields::contains_written, which takes keys in that form; fields::contains takes keys as they are given and escapes
 * them.
 *
 * A field with one of them writes the key twice. Avoiding that is up to the caller: release builds write the line as it
 * is, and debug builds report it through JSPDLOG_ASSERT. The error key is not in the list, because a field may use it
 * in a line without the exception of an exception call. In a line with one, it is reserved as well, so check
 * options.error_key too for fields that go into such lines.
 *
 * @code
 * for (const std::string &key : jspdlog::reserved_keys(options))
 * {
 *     assert(!request_fields.contains_written(key));
 * }
 * @endcode
 */
[[nodiscard]] inline std::vector<std::string> reserved_keys(const json_options &options)
{
    std::vector<std::string> keys;
    const auto add = [&keys](const std::string &key) {
        detail::with_written_key(key, [&keys](std::string_view written) { keys.emplace_back(written); });
    };
    const auto add_enabled = [&add](const std::optional<std::string> &key) {
        if (key)
        {
            add(*key);
        }
    };
    add_enabled(options.timestamp_key);
    add_enabled(options.logger_key);
    add_enabled(options.level_key);
    add_enabled(options.severity_key);
    add_enabled(options.process_key);
    add_enabled(options.thread_key);
    if (options.source_key && options.source_flat)
    {
        add(options.source_file_key);
        add(options.source_line_key);
        add(options.source_function_key);
    }
    else
    {
        add_enabled(options.source_key);
    }
    detail::writer_access::append_keys(options.static_fields, keys);
    add(options.message_key);
    return keys;
}

/**
 * @brief An spdlog formatter that renders every message as one JSON object.
 *
 * The line holds the header fields chosen in json_options, the call site if source_key is set (as an object, or as
 * three fields with source_flat), the static fields of the options, the fields of a json_logger call and the message. A
 * payload written by a json_logger is split into fields, the exception of an exception call and the message. The
 * exception becomes an object under the error key of these options, with their names for its members, after the bound
 * fields, so a line follows one set of options however many loggers share the sink. Any other payload is escaped whole
 * into the message field, so the line is valid JSON whoever logged it.
 *
 * Debug builds check through JSPDLOG_ASSERT that no field of a line has one of the reserved_keys of these options, nor
 * the error key in a line with the exception of an exception call.
 *
 * Like spdlog's own formatters it keeps a timestamp cache and is called under the sink's mutex, so give each sink its
 * own instance. Use install_json_formatter to install it, or call format from a callback sink.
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
     * @brief Creates a formatter for the given options. Throws std::invalid_argument when they would write a key twice:
     * among the header, source, message and error keys and those of the static fields, among the call site object's
     * keys, or among the exception object's keys.
     */
    explicit json_formatter(json_options options = {})
        : json_formatter(std::move(options), detail::process_token())
    {
    }

    /** @brief Appends one line, ending in the configured line terminator, to dest. */
    void format(const spdlog::details::log_msg &msg, spdlog::memory_buf_t &dest) override
    {
        bool first = true;
        const auto key = [&](const std::string &quoted_key_colon) {
            if (!first)
            {
                dest.push_back(',');
            }
            first = false;
            detail::append(dest, quoted_key_colon);
        };

        dest.push_back('{');
        if (opts_.timestamp_key)
        {
            key(timestamp_key_);
            append_timestamp_(msg, dest);
        }
        if (opts_.logger_key)
        {
            key(logger_key_);
            detail::append_json_quoted(dest, detail::view(msg.logger_name));
        }
        if (opts_.level_key)
        {
            key(level_key_);
            detail::append(dest, level_texts_[level_index_(msg)]);
        }
        if (opts_.severity_key)
        {
            key(severity_key_);
            detail::append(dest, severity_texts_[level_index_(msg)]);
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
        if (opts_.source_key && !msg.source.empty())
        {
            if (opts_.source_flat)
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

        const std::string_view payload = detail::view(msg.payload);
        const detail::parsed_payload parsed = detail::parse_payload(payload, token_);
        JSPDLOG_ASSERT(
            !parsed.other_token,
            "jspdlog: a payload with another module's token; pass the json_logger to that module or clone() it instead "
            "of attach, adopt or a constructor on a shared sink"
        );
        if (parsed.ours)
        {
            JSPDLOG_ASSERT(
                !detail::clashes(
                    parsed.fields,
                    reserved_,
                    parsed.exception.empty() ? std::string_view{}
                                             : std::string_view{error_key_.data(), error_key_.size() - 1}
                ),
                "jspdlog: a field has a reserved key of the line"
            );
            append_fields(parsed.fields.substr(0, parsed.split));
            if (!parsed.exception.empty())
            {
                key(error_key_);
                append_exception_(dest, parsed.exception);
            }
            append_fields(parsed.fields.substr(parsed.split));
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
        detail::append(dest, eol_);
    }

    /** @brief Returns a copy with the same options and token and an empty timestamp cache. */
    [[nodiscard]] std::unique_ptr<spdlog::formatter> clone() const override
    {
        return std::unique_ptr<spdlog::formatter>(new json_formatter(opts_, token_));
    }

private:
    friend class json_logger;

    /** @brief Creates a formatter that recognizes payloads with the given token, and escapes the keys once. */
    json_formatter(json_options options, const detail::payload_token &token)
        : opts_(std::move(options)),
          token_(token),
          eol_(opts_.eol.value_or(spdlog::details::os::default_eol)),
          message_key_(quote_key_(opts_.message_key))
    {
        detail::validate(opts_);
        const auto prepare = [](const std::optional<std::string> &key) {
            return key ? quote_key_(*key) : std::string{};
        };
        timestamp_key_ = prepare(opts_.timestamp_key);
        logger_key_ = prepare(opts_.logger_key);
        level_key_ = prepare(opts_.level_key);
        severity_key_ = prepare(opts_.severity_key);
        process_key_ = prepare(opts_.process_key);
        thread_key_ = prepare(opts_.thread_key);
        source_key_ = prepare(opts_.source_key);
        source_file_key_ = quote_key_(opts_.source_file_key);
        source_line_key_ = quote_key_(opts_.source_line_key);
        source_function_key_ = quote_key_(opts_.source_function_key);
        error_key_ = quote_key_(opts_.error_key);
        error_type_key_ = quote_key_(opts_.error_type_key);
        error_message_key_ = quote_key_(opts_.error_message_key);
        error_cause_key_ = quote_key_(opts_.error_cause_key);
        for (const std::string &key : reserved_keys(opts_))
        {
            reserved_.push_back('"' + key + '"');
        }
        for (std::size_t i = 0; i < LEVEL_COUNT; ++i)
        {
            const std::string_view name = opts_.level_names
                                              ? std::string_view{(*opts_.level_names)[i]}
                                              : detail::level_name(static_cast<level>(static_cast<int>(i)));
            detail::append_json_quoted(level_texts_[i], name);
            severity_texts_[i] = std::to_string(opts_.severity_numbers[i]);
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
        while (!section.empty())
        {
            if (open > 0)
            {
                dest.push_back(',');
                detail::append(dest, error_cause_key_);
            }
            dest.push_back('{');
            ++open;
            detail::append(dest, error_type_key_);
            detail::append(dest, detail::take_section_value(section));
            const std::string_view message = detail::take_section_value(section);
            if (message != "null")
            {
                dest.push_back(',');
                detail::append(dest, error_message_key_);
                detail::append(dest, message);
            }
        }
        for (; open > 0; --open)
        {
            dest.push_back('}');
        }
    }

    /**
     * @brief Appends the timestamp as chosen by timestamp_style: an RFC 3339 string, or null for a year it cannot
     * write, or a number of milliseconds.
     *
     * An RFC 3339 string rebuilds its cached date and time part once per second.
     */
    void append_timestamp_(const spdlog::details::log_msg &msg, spdlog::memory_buf_t &dest)
    {
        static constexpr std::int64_t NANOS_PER_MILLI = 1'000'000;
        static constexpr std::int64_t NANOS_PER_MICRO = 1'000;
        const auto since_epoch = msg.time.time_since_epoch();
        if (opts_.timestamp_style == timestamp_format::epoch_millis)
        {
            detail::append_int(dest, std::chrono::floor<std::chrono::milliseconds>(since_epoch).count());
            return;
        }
        // The fraction is 0 to 999999999 nanoseconds for times before the epoch too. std::chrono::floor is not enough:
        // subtracting its result would overflow at the lowest time of a nanosecond clock.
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
        if (out_of_range_)
        {
            detail::append(dest, std::string_view{"null"});
            return;
        }
        detail::append(dest, cached_prefix_);
        switch (opts_.timestamp_style)
        {
        case timestamp_format::rfc3339_micros:
            detail::append_digits(dest, nanos / NANOS_PER_MICRO, MICRO_DIGITS);
            break;
        case timestamp_format::rfc3339_nanos:
            detail::append_digits(dest, nanos, NANO_DIGITS);
            break;
        case timestamp_format::rfc3339_millis:
        case timestamp_format::epoch_millis: // Returned above.
            detail::append_digits(dest, nanos / NANOS_PER_MILLI, MILLI_DIGITS);
            break;
        }
        detail::append(dest, zone_);
    }

    /** @brief Builds the cached parts of the RFC 3339 string of one second: everything but the fraction. */
    void cache_second_(std::chrono::seconds second)
    {
        static constexpr int MINUTES_PER_HOUR = 60;
        detail::broken_down parts;
        const bool local = opts_.time_type != spdlog::pattern_time_type::utc;
        out_of_range_ = !detail::break_down(second.count(), local, parts);
        cached_second_ = second;
        if (out_of_range_)
        {
            return;
        }
        cached_prefix_.clear();
        cached_prefix_.push_back('"');
        detail::append_date_time(cached_prefix_, parts);
        cached_prefix_.push_back('.');
        zone_.clear();
        if (parts.utc)
        {
            zone_ = "Z\"";
            return;
        }
        const int magnitude = parts.offset_minutes < 0 ? -parts.offset_minutes : parts.offset_minutes;
        zone_.push_back(parts.offset_minutes < 0 ? '-' : '+');
        detail::append_digits(zone_, magnitude / MINUTES_PER_HOUR, 2);
        zone_.push_back(':');
        detail::append_digits(zone_, magnitude % MINUTES_PER_HOUR, 2);
        zone_.push_back('"');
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
    /** @brief The line terminator. */
    std::string eol_;
    /** @brief The message key, quoted and followed by a colon. */
    std::string message_key_;
    /** @brief The header keys, quoted and followed by a colon. Empty for keys that are left out. */
    std::string timestamp_key_, logger_key_, level_key_, severity_key_, process_key_, thread_key_, source_key_;
    /** @brief The call site keys, quoted and followed by a colon. */
    std::string source_file_key_, source_line_key_, source_function_key_;
    /** @brief The keys of the exception of a call, quoted and followed by a colon. */
    std::string error_key_, error_type_key_, error_message_key_, error_cause_key_;
    /**
     * @brief The keys of reserved_keys in quotes, which debug builds look for in the fields of a line. Stored in every
     * build, so the layout does not depend on NDEBUG.
     */
    std::vector<std::string> reserved_;
    /** @brief The level names as quoted JSON strings, indexed by level. */
    std::array<std::string, LEVEL_COUNT> level_texts_;
    /** @brief The severity numbers in decimal, indexed by level. */
    std::array<std::string, LEVEL_COUNT> severity_texts_;
    /** @brief The second of the cached timestamp part, empty before the first line. */
    std::optional<std::chrono::seconds> cached_second_;
    /** @brief Whether the cached second is in a year that RFC 3339 cannot write, so the timestamp is null. */
    bool out_of_range_ = false;
    /** @brief The quoted date and time up to the decimal point. */
    std::string cached_prefix_;
    /** @brief The UTC offset, or Z, with the closing quote. */
    std::string zone_;
};

/**
 * @brief Makes a logger that jspdlog does not wrap write JSON lines.
 *
 * Plain messages become {"message":"..."} with the header fields and the static fields of the options. Use it on the
 * default logger or on third-party loggers. It replaces the formatter of every sink of the logger, so call it in the
 * module that owns the sinks, as json_logger describes. Throws std::invalid_argument when the options would write a key
 * twice.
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

/**
 * @brief Ready-made json_options for the field names of common log ingestion schemas.
 *
 * A preset is a function that returns a filled json_options, so change any member afterwards. Each one leaves the call
 * site off: set source_key to any text, or to the key the schema names, to turn it on. The exception of an exception
 * call goes under the key the schema uses for it, in an object with the member names of the schema. Put
 * schema fields that are not per call, such as ecs.version, into static_fields, which every preset leaves empty. The
 * trace context has a form per schema too: ecs_trace_fields, gcp_trace_fields and datadog_trace_fields, while the keys
 * of trace_fields are already OpenTelemetry's.
 *
 * @code
 * auto options = jspdlog::presets::ecs();
 * options.source_key = "source"; // also write the call site
 * jspdlog::json_logger logger("app", sink, options);
 * @endcode
 */
namespace presets
{

/** @brief The table of level names of json_options, from trace to off. */
using level_name_table = std::array<std::string, jspdlog::detail::LEVEL_COUNT>;

/**
 * @brief Elastic Common Schema: @timestamp in UTC, log.level, log.logger, process.pid, process.thread.id, the call
 * site as log.origin.file.name, log.origin.file.line and log.origin.function, and exceptions under error with type and
 * message, which are error.type and error.message once Elasticsearch expands the dotted keys. ECS requires ecs.version
 * in every event; set it in static_fields, since only you know which version your index templates use.
 */
inline json_options ecs()
{
    json_options o;
    o.timestamp_key = "@timestamp";
    o.time_type = spdlog::pattern_time_type::utc;
    o.level_key = "log.level";
    o.level_names = level_name_table{{"trace", "debug", "info", "warn", "error", "critical", "off"}};
    o.logger_key = "log.logger";
    o.process_key = "process.pid";
    o.thread_key = "process.thread.id";
    o.source_flat = true;
    o.source_file_key = "log.origin.file.name";
    o.source_line_key = "log.origin.file.line";
    o.source_function_key = "log.origin.function";
    o.eol = "\n";
    return o;
}

/**
 * @brief Google Cloud Logging structured logs, as read from stdout by Cloud Run, GKE and the Ops Agent: severity, time
 * as an RFC 3339 string with nanoseconds in UTC, and the message. The logger, process and thread fields stay, as
 * fields of the JSON payload. The call site is off. To write it where Cloud Logging
 * looks, set source_key to logging.googleapis.com/sourceLocation: its file, line and function members already have
 * the names of that field.
 */
inline json_options gcp()
{
    json_options o;
    o.timestamp_key = "time";
    o.time_type = spdlog::pattern_time_type::utc;
    o.timestamp_style = timestamp_format::rfc3339_nanos;
    o.level_key = "severity";
    o.level_names = level_name_table{{"DEBUG", "DEBUG", "INFO", "WARNING", "ERROR", "CRITICAL", "DEFAULT"}};
    o.eol = "\n";
    return o;
}

/**
 * @brief Datadog log attributes: the status that Datadog remaps, the date as epoch milliseconds, logger.name and
 * logger.thread_name, and exceptions under error with kind and message.
 */
inline json_options datadog()
{
    json_options o;
    o.timestamp_key = "timestamp";
    o.timestamp_style = timestamp_format::epoch_millis;
    o.level_key = "status";
    o.level_names = level_name_table{{"trace", "debug", "info", "warn", "error", "critical", "off"}};
    o.logger_key = "logger.name";
    o.thread_key = "logger.thread_name";
    o.process_key = std::nullopt;
    o.error_type_key = "kind";
    o.eol = "\n";
    return o;
}

/**
 * @brief The OpenTelemetry log data model as flat JSON, for a collector's filelog receiver: timestamp, severity_text,
 * severity_number and body, with the call site as code.file.path (the base name), code.line.number and
 * code.function.name, process.pid, thread.id and exceptions under exception with type and message.
 */
inline json_options otel()
{
    json_options o;
    o.timestamp_key = "timestamp";
    o.time_type = spdlog::pattern_time_type::utc;
    o.timestamp_style = timestamp_format::rfc3339_nanos;
    o.level_key = "severity_text";
    o.level_names = level_name_table{{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "OFF"}};
    o.severity_key = "severity_number";
    o.message_key = "body";
    o.logger_key = "logger";
    o.process_key = "process.pid";
    o.thread_key = "thread.id";
    o.source_flat = true;
    o.source_file_key = "code.file.path";
    o.source_line_key = "code.line.number";
    o.source_function_key = "code.function.name";
    o.error_key = "exception";
    o.eol = "\n";
    return o;
}

} // namespace presets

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
 * @brief The place of a logging call: file, line and function.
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
 * The file and function are pointers, not copies: they must outlive the logging call, which string literals and the
 * compiler's names do. With an asynchronous logger they must live as long as the queued line, which spdlog does not
 * copy them into.
 */
class call_site
{
public:
    // The builtins are default arguments of a constructor that is not a template. GCC evaluates a builtin in the
    // default argument of a function template where the template is written instead of where it is called, which a
    // constructor default argument avoids.
    /** @brief Records the place where it is constructed. Leave every argument at its default. */
    // Implicit on purpose: a parameter declared as call_site where = {} must work.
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
     * stands for no call site, which a json_formatter leaves out of the line. A null function is written as an empty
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

namespace detail
{

/** @brief std::type_identity for C++17, used to keep a parameter out of template argument deduction. */
template <typename T>
struct type_identity
{
    /** @brief The type itself. */
    using type = T;
};

#if JSPDLOG_STD_FORMAT
#if defined(__cpp_lib_format) && __cpp_lib_format >= 202311L
#define JSPDLOG_HAS_RUNTIME_FORMAT 1
/** @brief The type of std::runtime_format(...). */
using runtime_format_string = decltype(std::runtime_format(std::string_view{}));
#else
#define JSPDLOG_HAS_RUNTIME_FORMAT 0
/** @brief std::format has no runtime format strings before C++26, so no argument has this type. */
struct runtime_format_string
{
    runtime_format_string() = delete;
};
#endif
#else
#define JSPDLOG_HAS_RUNTIME_FORMAT 1
/** @brief The type of fmt::runtime(...) in the {fmt} version in use. */
using runtime_format_string = decltype(spdlog::fmt_lib::runtime(""));
#endif

#if JSPDLOG_STD_FORMAT
/** @brief The text of a format string: std::format_string, or a plain std::string_view in older standard libraries. */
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
#endif

/**
 * @brief Whether a type is a char array: a string literal or a buffer filled at run time. A reference parameter deduces
 * both as an array of char, so the two cannot be told apart.
 */
template <typename S>
inline constexpr bool is_char_buffer_v = std::is_array_v<S> && std::is_same_v<std::remove_extent_t<S>, char>;

/**
 * @brief Whether a type is a string a call may pass as a message: a std::string, std::string_view, C string or char
 * array, string literals included.
 */
template <typename S>
inline constexpr bool is_runtime_string_v =
    std::is_same_v<S, std::string> || std::is_same_v<S, std::string_view> || std::is_same_v<S, const char *> ||
    std::is_same_v<S, char *> || is_char_buffer_v<S>;

/** @brief Whether a message is a format string: with arguments, anything {fmt} or std::format may accept as one. */
template <typename S, std::size_t ArgCount>
inline constexpr bool is_format_source_v =
    ArgCount != 0 && std::is_convertible_v<const S &, spdlog::fmt_lib::string_view>;

/** @brief Whether a message is taken as it is: a string without arguments. */
template <typename S, std::size_t ArgCount>
inline constexpr bool is_plain_message_v = ArgCount == 0 && is_runtime_string_v<S>;

/** @brief Whether a call form takes the type as its exception: a std::exception or a std::exception_ptr. */
template <typename E>
inline constexpr bool is_exception_arg_v =
    std::is_base_of_v<std::exception, E> || std::is_same_v<E, std::exception_ptr>;

/**
 * @brief Enables an overload for exceptions only. The exception parameter is a template, not a const std::exception
 * reference, because the standard library of MSVC gives std::exception a constructor that takes a const char pointer
 * and an int, so a braced list such as {"k", 1} would convert to one.
 */
template <typename E>
using if_exception = std::enable_if_t<is_exception_arg_v<E>, int>;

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
        const char *const end = std::find(std::begin(s), std::end(s), '\0');
        return std::string_view{std::begin(s), static_cast<std::size_t>(end - std::begin(s))};
    }
    else
    {
        return std::string_view{s};
    }
}

#if JSPDLOG_HAS_EXCEPTIONS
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
 * @brief Cuts the buffer back to size, which drops what a serializer wrote before it threw, and writes the placeholder
 * of the value, with the message of ex if there is one and what() gives it.
 */
inline void write_failed_value(spdlog::memory_buf_t &out, std::size_t size, const std::exception *ex)
{
    out.resize(size);
    spdlog::memory_buf_t text;
    append(text, "<jspdlog: serializer threw");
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
#endif

/**
 * @brief The fields of one logging call.
 *
 * A braced list is kept as references to its keys and values, which live until the end of the full expression that
 * contains the call, and is serialized only when the line is written. So a call at a disabled level serializes nothing.
 * A fields object is referenced whole; it is already serialized. Not copyable, and never named in user code.
 */
class call_fields
{
public:
    /** @brief The most pairs a braced list may hold. A larger set is built as a fields object. */
    static constexpr std::size_t CAPACITY = 16;

    /** @brief Creates an empty set, for a call with an empty braced list. */
    call_fields() noexcept = default;

    /** @brief Refers to a fields object, which must outlive the call. */
    // Implicit on purpose: a fields object is passed to a logging call as it is.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    call_fields(const fields &f) noexcept
        : named_(&f)
    {
    }

    /**
     * @brief Refers to the keys and values of a braced list. Keys may be anything convertible to std::string_view.
     *
     * Nothing is copied or moved, so the arguments must outlive the call, which temporaries in a braced list do.
     */
    template <typename K, typename V, typename... Rest>
    // Implicit on purpose: a braced list converts at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    call_fields(const K &key, const V &value, const Rest &...rest)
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

    /** @brief The fields object this refers to, or null for a braced list. */
    [[nodiscard]] const fields *named() const noexcept { return named_; }

    /** @brief The number of key and value references of a braced list. */
    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    /** @brief The key of a reference. */
    [[nodiscard]] std::string_view key(std::size_t i) const noexcept { return refs_[i].key; }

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
        /** @brief Writes the whole field, with the type of the value restored: see write_item. */
        void (*write)(spdlog::memory_buf_t &, const ref &);
    };

    /** @brief The reference at index i. */
    [[nodiscard]] const ref &at(std::size_t i) const noexcept { return refs_[i]; }

    /**
     * @brief Appends a reference as a field: a comma, the key and the serialized value. This runs the serializer of the
     * value; one that throws leaves a placeholder as the value, and only std::bad_alloc is passed on.
     */
    static void append_ref(spdlog::memory_buf_t &out, const ref &r) { r.write(out, r); }

#ifdef _MSC_VER
// A lazy value that always throws makes the code after the call unreachable in these functions, which C4702 reports.
#pragma warning(push)
#pragma warning(disable : 4702)
#endif
    /**
     * @brief The function a reference stores to write its field. Value writes the value from its pointer; Plain says
     * that the key needs no escaping, so it is copied between quotes without a scan. Whether the key is plain is part
     * of the function, so a reference needs no flag, which keeps a braced list small and cheap to build.
     */
    template <void (*Value)(json_writer &, const void *), bool Plain>
    static void write_item(spdlog::memory_buf_t &out, const ref &r)
    {
        out.push_back(',');
        if constexpr (Plain)
        {
            out.push_back('"');
            out.append(r.key.data(), r.key.data() + r.key.size());
            out.push_back('"');
        }
        else
        {
            append_json_quoted(out, r.key);
        }
        out.push_back(':');
        // The writer, with its record of open objects and arrays, is of this value only.
        json_writer w = writer_access::to_buffer(out);
#if JSPDLOG_HAS_EXCEPTIONS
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
            write_failed_value(out, value_at, &ex);
            return;
        }
        catch (...)
        {
            write_failed_value(out, value_at, nullptr);
            return;
        }
#else
        Value(w, r.value);
#endif
        JSPDLOG_ASSERT(
            writer_access::complete(w), "jspdlog: a serializer left an object or array open, or wrote no value"
        );
    }

private:
    /**
     * @brief Serializes the value behind a pointer of type V, or runs it first when it is a lazy value and writes what
     * it returns.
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
    void add_(const K &key, const V &value, const Rest &...rest)
    {
        static_assert(
            std::is_convertible_v<const K &, std::string_view>, "fields: key must be convertible to std::string_view"
        );
        refs_[size_++] = ref{
            key_view(key),
            static_cast<const void *>(std::addressof(value)),
            &write_item<&write_ref_<V>, std::is_same_v<K, ::jspdlog::key>>,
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
 * @brief The keys of a braced list as they are written, so that keys are compared as the line has them. A key that
 * needs escaping, which few do, is escaped once into a buffer of this object; every other one is a view of the key as
 * given.
 */
class written_keys
{
public:
    /** @brief Takes the keys of the references of props, none for a fields object. */
    explicit written_keys(const call_fields &props)
    {
        // Where the quoted form of each key ends in the buffer, which is where it began for a key that needs none.
        std::array<std::size_t, call_fields::CAPACITY> ends; // NOLINT(cppcoreguidelines-pro-type-member-init,*-init)
        for (std::size_t i = 0; i < props.size(); ++i)
        {
            if (needs_escape(props.key(i)))
            {
                append_json_quoted(escaped_, props.key(i));
            }
            ends[i] = escaped_.size();
        }
        // The views are taken once the buffer has stopped growing.
        std::size_t begin = 0;
        for (std::size_t i = 0; i < props.size(); ++i)
        {
            keys_[i] =
                ends[i] == begin ? props.key(i) : std::string_view{escaped_.data() + begin + 1, ends[i] - begin - 2};
            begin = ends[i];
        }
    }

    written_keys(const written_keys &) = delete;
    written_keys &operator=(const written_keys &) = delete;
    ~written_keys() = default;

    /** @brief The key of the reference at index i as it is written, without quotes. */
    [[nodiscard]] std::string_view operator[](std::size_t i) const noexcept { return keys_[i]; }

private:
    /** @brief The quoted form of each key that needs escaping. */
    spdlog::memory_buf_t escaped_;
    /** @brief The keys. Only those of the references are set. */
    std::array<std::string_view, call_fields::CAPACITY> keys_;
};

/**
 * @brief The exception of an exception call: a pointer to a std::exception, or a pointer to a std::exception_ptr,
 * which may hold nothing. Both are null for a call without an exception.
 */
// NOLINTBEGIN(misc-non-private-member-variables-in-classes): plain data that lives for one logging call
struct exception_ref
{
    /** @brief The std::exception of the call, or null. */
    const std::exception *ex = nullptr;
    /** @brief The std::exception_ptr of the call, or null. */
    const std::exception_ptr *ptr = nullptr;
};
// NOLINTEND(misc-non-private-member-variables-in-classes)

/** @brief Refers to the exception argument of a call, which must outlive the call. */
template <typename E>
exception_ref make_exception_ref(const E &ex) noexcept
{
    if constexpr (std::is_same_v<E, std::exception_ptr>)
    {
        return {nullptr, std::addressof(ex)};
    }
    else
    {
        return {std::addressof(ex), nullptr};
    }
}

/**
 * @brief Appends the type and message of the exception and of each cause as the exception section of a payload writes
 * them, nothing for a call without an exception and null for a std::exception_ptr that holds nothing.
 */
inline void write_exception_pairs(spdlog::memory_buf_t &out, const exception_ref &exception)
{
    const auto pair = [&out](std::string_view type, const std::optional<std::string_view> &message) {
        append_json_quoted(out, type);
        if (message)
        {
            append_json_quoted(out, *message);
        }
        else
        {
            append(out, "null");
        }
    };
    if (exception.ex != nullptr)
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
 * @brief Appends the exception section of a payload, as write_exception_pairs does. If writing it throws, other than
 * std::bad_alloc, the section holds one pair that says so, so the line is still written.
 */
inline void write_exception_section(spdlog::memory_buf_t &out, const exception_ref &exception)
{
#if JSPDLOG_HAS_EXCEPTIONS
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
#else
    write_exception_pairs(out, exception);
#endif
}

} // namespace detail

/**
 * @brief The message of a logging call, with the place where the call was written.
 *
 * With arguments, the message is a format string for them: a string literal, which is checked at compile time where
 * {fmt} or std::format can, any other compile-time format string they accept, or fmt::runtime(text), which is checked
 * at run time. Without arguments, a string literal, std::string, std::string_view, C string or char array is the
 * message as it is, not a format string, as in spdlog: braces stay as they are. A char array ends at its first null
 * character.
 *
 * Logging functions take it by value, so the call site is captured by default arguments and no macro is needed.
 */
template <typename... Args>
class basic_message
{
public:
    /** @brief Converts the format string of a call with arguments, capturing the call site of the logging function. */
    template <typename S, std::enable_if_t<detail::is_format_source_v<S, sizeof...(Args)>, int> = 0>
    // Implicit on purpose: a message must convert at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    JSPDLOG_FORMAT_CONSTEVAL basic_message(const S &s, call_site where = call_site())
        : fmt_(s), where_(where)
    {
    }

    /** @brief Converts a message that is taken as it is, capturing the call site of the logging function. */
    template <typename S, std::enable_if_t<detail::is_plain_message_v<S, sizeof...(Args)>, int> = 0>
    // Implicit on purpose: a message must convert at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    basic_message(const S &s, call_site where = call_site())
        : fmt_(empty_format_()), plain_(detail::message_view(s)), is_plain_(true), where_(where)
    {
    }

#if JSPDLOG_HAS_RUNTIME_FORMAT
    /** @brief Converts fmt::runtime(...), capturing the call site of the logging function. */
    // Implicit on purpose: a message must convert at the call.
    // NOLINTNEXTLINE(cppcoreguidelines-explicit-constructor,google-explicit-constructor,misc-explicit-constructor)
    basic_message(detail::runtime_format_string r, call_site where = call_site())
        : fmt_(r), where_(where)
    {
    }
#endif

    /** @brief Whether the message is taken as it is. Then plain gives it, and else format does. */
    [[nodiscard]] bool is_plain() const noexcept { return is_plain_; }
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
    static const spdlog::format_string_t<Args...> &empty_format_()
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
    /** @brief The call site. */
    call_site where_;
};

/** @brief The message parameter of a logging function, whose arguments are deduced from the other parameters. */
template <typename... Args>
using message_t = basic_message<typename detail::type_identity<Args>::type...>;

namespace detail
{

/** @brief An empty set of fields, shared by the call forms without fields. */
inline const call_fields &empty_call_fields()
{
    static const call_fields EMPTY{};
    return EMPTY;
}

/**
 * @brief The call forms of a logger: trace, debug, info, warn, error and critical, and log with the level as the first
 * argument.
 *
 * Each of them takes a message with its format arguments; fields; fields and a message; an exception, with fields if
 * given; an exception and a message; or an exception, fields and a message. A single argument of another type is
 * deleted. json_logger documents what they write.
 *
 * Derived provides dispatch_, which takes the level, the exception_ref, the fields, the call site, the payload kind and
 * a function that appends the message, and decides whether anything is written.
 */
template <typename Derived>
class call_api
{
public:
    /** @brief Writes a message: a format string with its arguments, or a string as it is. */
    template <typename... Args>
    void log(level lvl, message_t<Args...> m, Args &&...args) const
    {
        log_message_(lvl, {}, empty_call_fields(), m, std::forward<Args>(args)...);
    }

    /** @brief Writes a line with fields only, without a message. */
    void log(level lvl, const call_fields &f, call_site where = call_site()) const { log_fields_(lvl, {}, f, where); }

    /** @brief Writes fields and a message. */
    template <typename... Args>
    void log(level lvl, const call_fields &f, message_t<Args...> m, Args &&...args) const
    {
        log_message_(lvl, {}, f, m, std::forward<Args>(args)...);
    }

    /**
     * @brief Writes an exception under the error key of the sink, with fields if given and without a message. The
     * fields have a default and are not a separate overload, so a braced list cannot be taken for the call site.
     */
    template <typename E, if_exception<E> = 0>
    void log(level lvl, const E &ex, const call_fields &f = empty_call_fields(), call_site where = call_site()) const
    {
        log_fields_(lvl, make_exception_ref(ex), f, where);
    }

    /** @brief Writes an exception and a message. */
    template <typename E, if_exception<E> = 0, typename... Args>
    void log(level lvl, const E &ex, message_t<Args...> m, Args &&...args) const
    {
        log_message_(lvl, make_exception_ref(ex), empty_call_fields(), m, std::forward<Args>(args)...);
    }

    /** @brief Writes an exception, fields and a message. */
    template <typename E, if_exception<E> = 0, typename... Args>
    void log(level lvl, const E &ex, const call_fields &f, message_t<Args...> m, Args &&...args) const
    {
        log_message_(lvl, make_exception_ref(ex), f, m, std::forward<Args>(args)...);
    }

    /** @brief Rejects a single argument that is not a string. Put typed values in fields. */
    template <typename T, std::enable_if_t<is_rejected_message_v<T>, int> = 0>
    void log(level lvl, const T &) const = delete;

// Defines the call forms for one level. Undefined right after use.
#define JSPDLOG_DETAIL_LEVEL_FUNCTIONS(name, lvl)                                                                      \
    template <typename... Args>                                                                                        \
    void name(message_t<Args...> m, Args &&...args) const                                                              \
    {                                                                                                                  \
        log_message_(lvl, {}, empty_call_fields(), m, std::forward<Args>(args)...);                                    \
    }                                                                                                                  \
    void name(const call_fields &f, call_site where = call_site()) const                                               \
    {                                                                                                                  \
        log_fields_(lvl, {}, f, where);                                                                                \
    }                                                                                                                  \
    template <typename... Args>                                                                                        \
    void name(const call_fields &f, message_t<Args...> m, Args &&...args) const                                        \
    {                                                                                                                  \
        log_message_(lvl, {}, f, m, std::forward<Args>(args)...);                                                      \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0>                                                                         \
    void name(const E &ex, const call_fields &f = empty_call_fields(), call_site where = call_site()) const            \
    {                                                                                                                  \
        log_fields_(lvl, make_exception_ref(ex), f, where);                                                            \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0, typename... Args>                                                       \
    void name(const E &ex, message_t<Args...> m, Args &&...args) const                                                 \
    {                                                                                                                  \
        log_message_(lvl, make_exception_ref(ex), empty_call_fields(), m, std::forward<Args>(args)...);                \
    }                                                                                                                  \
    template <typename E, if_exception<E> = 0, typename... Args>                                                       \
    void name(const E &ex, const call_fields &f, message_t<Args...> m, Args &&...args) const                           \
    {                                                                                                                  \
        log_message_(lvl, make_exception_ref(ex), f, m, std::forward<Args>(args)...);                                  \
    }                                                                                                                  \
    template <typename T, std::enable_if_t<is_rejected_message_v<T>, int> = 0>                                         \
    void name(const T &) const = delete;

    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(trace, level::trace)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(debug, level::debug)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(info, level::info)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(warn, level::warn)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(error, level::err)
    JSPDLOG_DETAIL_LEVEL_FUNCTIONS(critical, level::critical)
#undef JSPDLOG_DETAIL_LEVEL_FUNCTIONS

private:
    friend Derived;
    /** @brief Only Derived makes one. */
    call_api() = default;

    /** @brief The logger these forms belong to. */
    [[nodiscard]] const Derived &self_() const noexcept { return static_cast<const Derived &>(*this); }

    /** @brief Writes a line with fields only. */
    void log_fields_(level lvl, exception_ref ex, const call_fields &f, call_site where) const
    {
        self_().dispatch_(lvl, ex, f, where, KIND_FIELDS, [](spdlog::memory_buf_t & /*out*/) {});
    }

    /** @brief Writes fields and a message: a plain one as it is, a format string with its arguments. */
    template <typename... Args>
    void log_message_(
        level lvl, exception_ref ex, const call_fields &f, const basic_message<Args...> &m, Args &&...args
    ) const
    {
        self_().dispatch_(lvl, ex, f, m.where(), KIND_MESSAGE, [&](spdlog::memory_buf_t &out) {
            if (m.is_plain())
            {
                append_json_quoted(out, m.plain());
                return;
            }
            spdlog::memory_buf_t msg;
#if JSPDLOG_STD_FORMAT
            std::vformat_to(std::back_inserter(msg), format_text(m.format()), std::make_format_args(args...));
#else
            spdlog::fmt_lib::format_to(std::back_inserter(msg), m.format(), std::forward<Args>(args)...);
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
 * share the bound fields, which are immutable: with returns a child that adds fields to every line it writes, which is
 * how inner code adds context without affecting its caller. Copying a json_logger copies two pointers. A
 * default-constructed or moved-from json_logger is a null logger, which writes nothing.
 *
 * The logging calls are const and only read the json_logger, so inner code can take a const reference, and several
 * threads can log through one json_logger, its copies and its children at once. Whether their lines are written safely
 * is up to the sinks, as in spdlog: use the _mt sinks when logging from several threads.
 *
 * Each level has three call forms, also available through log with the level as the first argument. A message is what
 * basic_message takes: a format string with its arguments, or a string that is written as it is.
 *
 * @code
 * logger.info("loaded {} items", n);    // a message
 * logger.info({"items", n});            // fields only, no message
 * logger.info({"items", n}, "loaded");  // fields and a message
 * logger.info({"plan", [&] { return explain(q); }}, "planned");  // a lazy value
 * @endcode
 *
 * Each level also has three call forms that take an exception first, a std::exception or a std::exception_ptr,
 * followed by optional fields, by a message, or by fields and a message. They write the exception under
 * json_options::error_key, as an object with its type name and message, and its nested causes under
 * json_options::error_cause_key. A std::exception_ptr to something else is written with the type unknown and no
 * message, and one that holds nothing is written as null. The exception comes after the bound fields and before the new
 * fields of the call. The error key is a reserved key in such a line, so a field with it writes the key twice, which
 * avoiding is up to the caller. The exception is written only when the line is, so a call at a disabled level computes
 * nothing.
 *
 * @code
 * try { connect(); }
 * catch (const std::exception &ex) { logger.error(ex, {"host", host}, "connect failed"); }
 * catch (...) { logger.error(std::current_exception(), {"host", host}, "connect failed"); }
 * @endcode
 *
 * A braced list is kept as references and serialized only when the line is written, so a call at a disabled level
 * serializes nothing and a braced list holds at most 16 pairs. A value in it may be a callable that takes no
 * arguments, which runs only when the line is written, in the calling thread, and whose result is the value. That
 * means whenever the logger's level lets the call through, even if each sink then drops the line because of a higher
 * level of its own. Lazy values are allowed only here, not in a fields object or with. The format arguments of a call
 * are evaluated before the call; the JSPDLOG_* macros at the end of this header skip them too when the level is off.
 * With spdlog v1's backtrace enabled, a call below the logger's level counts as written: spdlog formats it and stores
 * it for dump_backtrace, so its values are serialized and its arguments run.
 *
 * The message is always a JSON string, and a single argument that is not a string is rejected at compile time: put
 * values that should keep their type in fields. With arguments, a string literal is a format string checked at compile
 * time. Without them, a literal, std::string, std::string_view, C string or char array is taken as it is. Convert other
 * string types first.
 *
 * Every call records its file, line and function, and the formatter writes them when json_options::source_key is set.
 * The function is the short name the compiler gives, which differs between compilers. A function that logs for its
 * caller records the caller's place with at.
 *
 * Lines list the header fields, the static fields of the sink, the bound fields of outer and inner loggers, the fields
 * of the call and then the message. A key that appears again, in an inner logger or in a call, replaces the value and
 * stays where it first appeared.
 *
 * The options belong to the sinks. The constructors and adopt install a json_formatter with the given options on every
 * sink of the spdlog::logger, replacing what was there, and throw std::invalid_argument when the options would write a
 * key twice. So on a sink shared with another json_logger the options of the logger created last apply to both, to
 * every part of their lines. attach wraps a logger without installing anything, for sinks that were set up with
 * install_json_formatter. A sink added to the spdlog::logger later, or shared with a plain spdlog logger, needs
 * install_json_formatter to get JSON lines. Like spdlog, the logging calls do not throw: an exception from a user
 * formatter goes to the spdlog::logger's error handler and the line is dropped.
 *
 * A serializer that throws, or a lazy value that does, while the line is written does not lose the line: the value is
 * written as the string "<jspdlog: serializer threw: what()>", with at most 256 bytes of what(), or without it for what
 * is not a std::exception. The exception of a call whose writing throws is written with the type
 * "<jspdlog: exception writer threw>" and no message. Only std::bad_alloc is passed on, to the error handler, as an
 * exception from formatting the message is, and the line is dropped. fields::insert and with serialize in the caller's
 * code, so they throw what a serializer throws. Without exceptions, a serializer cannot throw.
 *
 * Modules: a json_formatter takes fields only from payloads with its own token, and each executable and shared library
 * may have a token of its own, as Windows DLLs and libraries with hidden symbols do. The token travels with a
 * json_logger and its copies, so the module that owns a sink creates the json_loggers and the error handlers for it,
 * and other modules receive a json_logger, or clone one. They never construct, adopt or attach a json_logger,
 * install_json_formatter or make_error_handler with a sink that they do not own. Otherwise the line stays valid JSON,
 * but its fields appear inside the message, and a debug build reports it through JSPDLOG_ASSERT. All modules of a
 * process use the same version of jspdlog.
 */
class json_logger : public detail::call_api<json_logger>
{
public:
    /**
     * @brief A null logger, which writes nothing.
     *
     * Every logging call is dropped before its arguments are looked at, should_log is false, log_level is off,
     * set_level, flush and flush_on do nothing, name and context are empty, with returns another null logger and
     * spdlog_logger is null. Use it for a member that is set later. A moved-from logger is a null logger too.
     */
    json_logger() noexcept = default;

    /** @brief Creates a logger writing to one sink. Throws std::invalid_argument if the sink is null or the options
     * would write a key twice. */
    json_logger(std::string name, spdlog::sink_ptr sink, const json_options &options = {})
        : json_logger(make_logger_(std::move(name), std::move(sink)), options)
    {
    }

    /** @brief Creates a logger writing to several sinks. Throws like the constructor for one sink. */
    json_logger(std::string name, spdlog::sinks_init_list sinks, const json_options &options = {})
        : json_logger(std::move(name), sinks.begin(), sinks.end(), options)
    {
    }

    /** @brief Creates a logger writing to a range of sinks. Throws like the constructor for one sink. */
    template <
        typename It,
        std::enable_if_t<std::is_constructible_v<spdlog::sink_ptr, typename std::iterator_traits<It>::reference>, int> =
            0>
    json_logger(std::string name, It first, It last, const json_options &options = {})
        : json_logger(make_logger_(std::move(name), first, last), options)
    {
    }

    /**
     * @brief Wraps an existing spdlog::logger, for example an async logger.
     *
     * The formatter of the logger's sinks is replaced by a json_formatter, which affects everyone using that
     * spdlog::logger or those sinks. Its level and error handler stay as they are. Call it in the module that owns the
     * sinks, as the class describes. Throws std::invalid_argument if the logger is null or the options would write a
     * key twice.
     */
    [[nodiscard]] static json_logger adopt(std::shared_ptr<spdlog::logger> logger, const json_options &options = {})
    {
        if (!logger)
        {
            throw std::invalid_argument("jspdlog: adopt() requires a non-null logger");
        }
        return {std::move(logger), options};
    }

    /**
     * @brief Wraps an spdlog::logger whose sinks already have a json_formatter, without touching them.
     *
     * Use it when sinks are set up once with install_json_formatter and shared by several loggers, each sink with its
     * own options. The formatters must be of the module that calls attach, as the class describes; another module that
     * wants a logger of its own clones one instead. A sink without a json_formatter writes the payload protocol, as
     * after set_pattern. Throws std::invalid_argument if the logger is null.
     *
     * @code
     * jspdlog::install_json_formatter(*file, jspdlog::presets::ecs());
     * jspdlog::install_json_formatter(*console, jspdlog::presets::gcp());
     * auto db = jspdlog::json_logger::attach(
     *     std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{file, console})
     * );
     * @endcode
     */
    [[nodiscard]] static json_logger attach(std::shared_ptr<spdlog::logger> logger)
    {
        if (!logger)
        {
            throw std::invalid_argument("jspdlog: attach() requires a non-null logger");
        }
        return {std::move(logger), attach_tag{}};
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
        ctx->values.merge(f);
        json_logger child = *this;
        child.context_ = std::move(ctx);
        return child;
    }

    /**
     * @brief Returns a logger with another name that shares this logger's sinks and bound fields.
     *
     * It has a new spdlog::logger, made by spdlog::logger::clone, which starts with the same sinks, level, flush level
     * and error handler; its level is its own from then on, and so is every other setting of the spdlog::logger. An
     * error handler of make_error_handler still reports under the name it was made with. The formatters of the sinks
     * stay as they are, and the new logger writes payloads they recognize, so this is how another module gets a logger
     * of its own. It keeps this logger's spdlog::logger alive, so a clone of a logger from make_async_logger keeps its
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
        auto holder = std::make_shared<cloned_logger>();
        holder->source = logger_;
        holder->logger = logger_->clone(std::move(name));
        json_logger copy = *this;
        // The aliasing constructor: the pointer is the new logger, and holding it keeps both loggers alive.
        copy.logger_ = std::shared_ptr<spdlog::logger>(holder, holder->logger.get());
        return copy;
    }

    /** @brief The fields bound to this logger by with. */
    [[nodiscard]] const fields &context() const noexcept { return ctx_().values; }

    /**
     * @brief The same logger with a fixed call site: logger.at(where).info(...).
     *
     * Every call form works, and where replaces the call site of the expression. The JSPDLOG_* macros take the result
     * too. It holds a copy of this logger, so it may be kept past it. A function that logs for its caller takes a
     * call_site parameter that defaults to {} and passes it on here.
     */
    [[nodiscard]] located_logger at(const call_site &where) const noexcept;

    /** @brief Whether the logger writes anywhere, that is, whether it is not a null logger. */
    explicit operator bool() const noexcept { return logger_ != nullptr; }

    /** @brief The logger name, as given at construction or taken from the adopted spdlog::logger. */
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

    /** @brief Sets the level below which calls are dropped, for every copy. */
    void set_level(level lvl)
    {
        if (logger_ != nullptr)
        {
            logger_->set_level(lvl);
        }
    }
    /**
     * @brief Whether a call at this level would be written. Use it to skip building expensive fields or arguments.
     *
     * With spdlog v1's backtrace enabled, a call at a level that should_log rejects is still stored for dump_backtrace;
     * guard with should_log only what the backtrace may miss.
     */
    [[nodiscard]] bool should_log(level lvl) const noexcept { return logger_ != nullptr && logger_->should_log(lvl); }
    /**
     * @brief Flushes every sink. On an asynchronous logger it only queues the request behind the waiting lines and
     * returns at once.
     *
     * It changes no setting, so unlike set_level and flush_on it is const, and code that only has a const json_logger
     * can call it.
     */
    void flush() const
    {
        if (logger_ != nullptr)
        {
            logger_->flush();
        }
    }

    /** @brief Flushes automatically after every line at this level or above. */
    void flush_on(level lvl)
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
     * Logging through it directly is safe: the message is escaped into the message field. Setting a pattern or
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
     * @brief The spdlog::logger that clone made, with the one it was made from. spdlog's asynchronous logger of v1 only
     * observes its thread pool, which the source may own.
     */
    struct cloned_logger
    {
        /** @brief The logger that was cloned, released last. */
        std::shared_ptr<spdlog::logger> source;
        /** @brief The clone, released first. */
        std::shared_ptr<spdlog::logger> logger;
    };

    /** @brief Selects the constructor that leaves the formatters of the sinks as they are. */
    struct attach_tag
    {
        explicit attach_tag() = default;
    };

    /** @brief Wraps a logger that is known not to be null. */
    json_logger(std::shared_ptr<spdlog::logger> logger, attach_tag /*tag*/)
        : logger_(std::move(logger)), context_(make_context_())
    {
    }

    /** @brief Installs a json_formatter on a logger that is known not to be null. */
    json_logger(std::shared_ptr<spdlog::logger> logger, const json_options &options)
        : json_logger(std::move(logger), attach_tag{})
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
     * @brief Whether a call at this level does any work: the level lets it through, or the spdlog v1 backtrace stores
     * it for dump_backtrace. spdlog then decides on its own whether to write the line, store it or both.
     */
    [[nodiscard]] bool processes_(level lvl) const noexcept
    {
#if JSPDLOG_SPDLOG_V2
        return should_log(lvl);
#else
        return logger_ != nullptr && (logger_->should_log(lvl) || logger_->should_backtrace());
#endif
    }

    /** @brief What every call form ends in: writes the line when the level lets it through. */
    template <typename WriteMessage>
    void dispatch_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &f,
        call_site where,
        char kind,
        const WriteMessage &write_message
    ) const
    {
        if (processes_(lvl))
        {
            emit_(lvl, ex, f, where, kind, write_message);
        }
    }

    /**
     * @brief Appends the bound fields and the per-call fields, serializing each per-call value that is written, and
     * returns where the bound part ends, as a size of the buffer: there the exception of a call goes.
     *
     * The per-call items are the entries of a fields object or the references of a braced list. Keys are compared as
     * they are written. A per-call item with the key of a bound field replaces its value at the bound field's position,
     * and a key that appears twice among the items takes the last value at the first position. Only the last value of a
     * repeated key is serialized, so an earlier one is never run. The bound part holds the bound keys and the items
     * after it the new ones. The cost is quadratic in the number of items, which a braced list limits to
     * call_fields::CAPACITY.
     */
    std::size_t append_props_(spdlog::memory_buf_t &out, const detail::call_fields &props) const
    {
        const context_data &ctx = ctx_();
        const fields *named = props.named();
        const std::size_t count = named != nullptr ? named->entries_.size() : props.size();
        if (count == 0)
        {
            detail::append(out, ctx.values.text_);
            return out.size();
        }
        if (named != nullptr && ctx.values.empty())
        {
            // A fields object has distinct keys, so with nothing bound its text is the whole list.
            const std::size_t bound_end = out.size();
            detail::append(out, named->text_);
            return bound_end;
        }
        const detail::written_keys braced(props);
        // The key of an item as it is written.
        const auto key_of = [&](std::size_t i) -> std::string_view {
            return named != nullptr ? named->key_of_(named->entries_[i]) : braced[i];
        };
        const auto append_item = [&](std::size_t i) {
            if (named != nullptr)
            {
                detail::append(out, named->text_of_(i));
            }
            else
            {
                detail::call_fields::append_ref(out, props.at(i));
            }
        };
        // Whether two items have one key. The keys of a fields object are distinct.
        const auto same_key = [&](std::size_t i, std::size_t j) {
            return named != nullptr ? i == j : key_of(i) == key_of(j);
        };
        const auto last_with_key_of = [&](std::size_t i) {
            std::size_t last = count - 1;
            while (!same_key(i, last))
            {
                --last;
            }
            return last;
        };
        const auto repeats_earlier = [&](std::size_t i) {
            for (std::size_t j = 0; j < i; ++j)
            {
                if (same_key(i, j))
                {
                    return true;
                }
            }
            return false;
        };
        // The last item with a bound key, or count when there is none.
        const auto last_for_bound = [&](std::string_view bound) {
            for (std::size_t i = count; i > 0; --i)
            {
                if (key_of(i - 1) == bound)
                {
                    return i - 1;
                }
            }
            return count;
        };
        const auto is_bound = [&](std::size_t i) {
            return ctx.values.index_of_(key_of(i)) != ctx.values.entries_.size();
        };
        for (std::size_t b = 0; b < ctx.values.entries_.size(); ++b)
        {
            const std::size_t over = last_for_bound(ctx.values.key_of_(ctx.values.entries_[b]));
            if (over == count)
            {
                detail::append(out, ctx.values.text_of_(b));
            }
            else
            {
                append_item(over);
            }
        }
        const std::size_t bound_end = out.size();
        for (std::size_t i = 0; i < count; ++i)
        {
            if (!is_bound(i) && !repeats_earlier(i))
            {
                append_item(last_with_key_of(i));
            }
        }
        return bound_end;
    }

    /**
     * @brief Logs a payload: the token, the kind, the sizes, the bound and per-call fields, the exception section and
     * then what write_message appends. spdlog runs the serialization while it formats the line, inside its error
     * handling, so the values of a braced list and the exception are serialized here and only when the line is written.
     *
     * The fields are an already escaped list, each entry starting with a comma, in the order append_props_ gives. The
     * message is appended as a quoted JSON string, so it is escaped once however many sinks the logger has.
     */
    template <typename WriteMessage>
    void emit_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &props,
        call_site where,
        char kind,
        const WriteMessage &write_message
    ) const
    {
        const context_data &ctx = ctx_();
        const auto write = [&](spdlog::memory_buf_t &out) {
            // The exception is held by reference and written here, when the line is, so a disabled level computes
            // nothing and an exception from writing it reaches the error handler.
            detail::write_payload(
                out,
                ctx.token,
                kind,
                [&](spdlog::memory_buf_t &fields) { return append_props_(fields, props); },
                [&](spdlog::memory_buf_t &section) { detail::write_exception_section(section, ex); }
            );
            write_message(out);
        };
        // The line type is int in spdlog v1 and unsigned in v2. The constructor of v2 reads the file name, and v2 would
        // turn a negative line into a large one, so a call site without a file or a positive line is passed as no
        // source location.
        using line_type = decltype(spdlog::source_loc{}.line);
        const spdlog::source_loc source =
            where.file() != nullptr && where.line() > 0
                ? spdlog::source_loc{where.file(), static_cast<line_type>(where.line()), where.function()}
                : spdlog::source_loc{};
        logger_->log(source, lvl, "{}", detail::deferred_payload<decltype(write)>{&write});
    }

    /** @brief The spdlog::logger shared by every copy, or null for a null logger. */
    std::shared_ptr<spdlog::logger> logger_;
    /** @brief The bound fields and what is derived from them, shared by every copy, or null for a null logger. */
    std::shared_ptr<const context_data> context_;
};

/**
 * @brief A json_logger with a fixed call site, made by json_logger::at.
 *
 * It has the call forms of json_logger and nothing else: each writes what the same call on the logger writes, with the
 * given call site. The JSPDLOG_* macros take it in place of a json_logger. It owns a copy of the logger.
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

    /** @brief Hands a call to the logger with the fixed call site in place of the one of the expression. */
    template <typename WriteMessage>
    void dispatch_(
        level lvl,
        detail::exception_ref ex,
        const detail::call_fields &f,
        call_site /*where*/,
        char kind,
        const WriteMessage &write_message
    ) const
    {
        logger_.dispatch_(lvl, ex, f, where_, kind, write_message);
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
 * @brief What the JSPDLOG_* macros need of a json_logger or a located_logger, without making it a member of the API.
 */
struct logger_access
{
    /**
     * @brief What keep returns for a logger argument of type L: a reference to a json_logger that outlives the macro,
     * and otherwise a json_logger of the macro's own.
     */
    template <typename L>
    using kept_logger = std::conditional_t<
        std::is_lvalue_reference_v<L> && std::is_base_of_v<json_logger, std::decay_t<L>>,
        const json_logger &,
        json_logger>;

    /**
     * @brief The logger a macro logs through, taken while the temporaries of its logger argument still live. A
     * temporary logger is moved in, so it lives as long as the macro needs it.
     */
    template <typename L, std::enable_if_t<!std::is_same_v<std::decay_t<L>, located_logger>, int> = 0>
    static kept_logger<L> keep(L &&logger, level /*lvl*/)
    {
        return std::forward<L>(logger);
    }

    /** @brief A located_logger as it is, since it owns its logger. */
    static located_logger keep(located_logger logger, level /*lvl*/) noexcept { return logger; }

    /** @brief Whether a call at this level reaches spdlog. */
    static bool processes(const json_logger &logger, level lvl) noexcept { return logger.processes_(lvl); }

    /** @brief The same for a located_logger, which asks its logger. */
    static bool processes(const located_logger &logger, level lvl) noexcept { return logger.logger_.processes_(lvl); }
};

/** @brief The number of bytes of a W3C trace id. */
inline constexpr std::size_t TRACE_ID_SIZE = 16;
/** @brief The number of bytes of a W3C span id, which traceparent calls parent-id. */
inline constexpr std::size_t SPAN_ID_SIZE = 8;

/** @brief Whether every byte is zero. */
template <std::size_t N>
bool all_zero(const std::array<std::uint8_t, N> &bytes) noexcept
{
    return std::all_of(bytes.begin(), bytes.end(), [](std::uint8_t b) { return b == 0; });
}

/** @brief The bytes as lowercase hex digits, two per byte, without a terminating null. */
template <std::size_t N>
std::array<char, 2 * N> lower_hex(const std::array<std::uint8_t, N> &bytes) noexcept
{
    static constexpr unsigned LOW_DIGIT_MASK = 0x0FU;
    std::array<char, 2 * N> out{};
    for (std::size_t i = 0; i < N; ++i)
    {
        const unsigned byte = bytes[i];
        out[2 * i] = HEX_DIGITS[byte >> 4U];
        out[(2 * i) + 1] = HEX_DIGITS[byte & LOW_DIGIT_MASK];
    }
    return out;
}

/** @brief Fills out from the first 2 * N characters of text. False when one of them is not a lowercase hex digit. */
template <std::size_t N>
bool read_lower_hex(std::string_view text, std::array<std::uint8_t, N> &out) noexcept
{
    for (std::size_t i = 0; i < N; ++i)
    {
        const std::size_t high = HEX_DIGITS.find(text[2 * i]);
        const std::size_t low = HEX_DIGITS.find(text[(2 * i) + 1]);
        if (high == std::string_view::npos || low == std::string_view::npos)
        {
            return false;
        }
        out[i] = static_cast<std::uint8_t>((high << 4U) | low);
    }
    return true;
}

/** @brief Inserts bytes as a string of lowercase hex digits. */
template <std::size_t N>
void insert_hex(fields &f, std::string_view key, const std::array<std::uint8_t, N> &bytes)
{
    const auto text = lower_hex(bytes);
    f.insert(key, std::string_view{text.data(), text.size()});
}

} // namespace detail

/**
 * @brief A W3C Trace Context: a 16-byte trace id, an 8-byte span id and the trace flags.
 *
 * Get one from a request header with parse_traceparent, or fill it from your tracing library, whose ids are the same
 * bytes. Bind it to a child logger with trace_fields, or with the preset form that your log backend reads.
 */
// NOLINTBEGIN(misc-non-private-member-variables-in-classes): plain data that a tracing library's ids are copied into
struct trace_context
{
    /** @brief The trace id, most significant byte first. */
    std::array<std::uint8_t, detail::TRACE_ID_SIZE> trace_id{};
    /** @brief The span id, which traceparent calls parent-id, most significant byte first. */
    std::array<std::uint8_t, detail::SPAN_ID_SIZE> span_id{};
    /** @brief The trace flags. Bit 0 is set when the caller sampled the trace. */
    std::uint8_t trace_flags = 0;

    /** @brief Whether both ids are non-zero, as W3C requires of a valid context. */
    [[nodiscard]] bool valid() const noexcept;
};
// NOLINTEND(misc-non-private-member-variables-in-classes)

inline bool trace_context::valid() const noexcept
{
    return !detail::all_zero(trace_id) && !detail::all_zero(span_id);
}

/**
 * @brief Parses a W3C traceparent header of version 00: "00-<32 hex>-<16 hex>-<2 hex>", the trace id, the span id and
 * the flags.
 *
 * The header must be exactly these 55 characters, with lowercase hex digits and ids that are not all zeros; pass the
 * value without surrounding whitespace. Anything else gives an empty optional. That includes headers of a later
 * version, although W3C Trace Context suggests that a receiver tries to read the version 00 parts of one.
 *
 * See https://www.w3.org/TR/trace-context/#traceparent-header
 */
[[nodiscard]] inline std::optional<trace_context> parse_traceparent(std::string_view header) noexcept
{
    // The offsets of the parts in "00-<trace id>-<span id>-<flags>".
    constexpr std::string_view VERSION = "00-";
    constexpr std::size_t TRACE_ID_DIGITS = 2 * detail::TRACE_ID_SIZE;
    constexpr std::size_t SPAN_ID_DIGITS = 2 * detail::SPAN_ID_SIZE;
    constexpr std::size_t FLAGS_DIGITS = 2;
    constexpr std::size_t TRACE_ID_AT = VERSION.size();
    constexpr std::size_t SPAN_ID_AT = TRACE_ID_AT + TRACE_ID_DIGITS + 1;
    constexpr std::size_t FLAGS_AT = SPAN_ID_AT + SPAN_ID_DIGITS + 1;
    constexpr std::size_t LENGTH = FLAGS_AT + FLAGS_DIGITS;

    if (header.size() != LENGTH || header.compare(0, VERSION.size(), VERSION) != 0 || header[SPAN_ID_AT - 1] != '-' ||
        header[FLAGS_AT - 1] != '-')
    {
        return std::nullopt;
    }
    trace_context ctx;
    std::array<std::uint8_t, 1> flags{};
    if (!detail::read_lower_hex({header.data() + TRACE_ID_AT, TRACE_ID_DIGITS}, ctx.trace_id) ||
        !detail::read_lower_hex({header.data() + SPAN_ID_AT, SPAN_ID_DIGITS}, ctx.span_id) ||
        !detail::read_lower_hex({header.data() + FLAGS_AT, FLAGS_DIGITS}, flags) || !ctx.valid())
    {
        return std::nullopt;
    }
    ctx.trace_flags = flags[0];
    return ctx;
}

/** @brief Key names for trace_fields. The defaults are the ones OpenTelemetry gives for log formats other than OTLP. */
struct trace_keys
{
    /** @brief Key of the trace id. */
    std::string trace_id = "trace_id";
    /** @brief Key of the span id. */
    std::string span_id = "span_id";
    /** @brief Key of the trace flags. An empty optional leaves them out. */
    std::optional<std::string> trace_flags = std::string{"trace_flags"};
};

/**
 * @brief The trace context as fields, to bind with json_logger::with: the ids in lowercase hex and the flags as two hex
 * digits, in this order.
 *
 * A context that is not valid, such as the one a tracing library returns when no span is active, gives no fields.
 *
 * @code
 * if (const auto ctx = jspdlog::parse_traceparent(request.header("traceparent")))
 * {
 *     const auto log = logger.with(jspdlog::trace_fields(*ctx));
 *     log.info("handling request");
 *     // {...,"trace_id":"4bf92f3577b34da6a3ce929d0e0e4736","span_id":"00f067aa0ba902b7","trace_flags":"01",...}
 * }
 * @endcode
 *
 * See https://opentelemetry.io/docs/specs/otel/compatibility/logging_trace_context/
 */
[[nodiscard]] inline fields trace_fields(const trace_context &ctx, const trace_keys &keys = {})
{
    fields f;
    if (ctx.valid())
    {
        detail::insert_hex(f, keys.trace_id, ctx.trace_id);
        detail::insert_hex(f, keys.span_id, ctx.span_id);
        if (keys.trace_flags)
        {
            detail::insert_hex(f, *keys.trace_flags, std::array<std::uint8_t, 1>{{ctx.trace_flags}});
        }
    }
    return f;
}

namespace presets
{

/**
 * @brief The trace context under the names of the Elastic Common Schema, trace.id and span.id, in lowercase hex. ECS
 * has no field for the flags. A context that is not valid gives no fields.
 *
 * See https://www.elastic.co/docs/reference/ecs/ecs-tracing
 */
[[nodiscard]] inline fields ecs_trace_fields(const trace_context &ctx)
{
    return jspdlog::trace_fields(ctx, {"trace.id", "span.id", std::nullopt});
}

/**
 * @brief The trace context as Google Cloud Logging reads it from a structured log: logging.googleapis.com/trace,
 * logging.googleapis.com/spanId and logging.googleapis.com/trace_sampled, which is bit 0 of the flags as a boolean. A
 * context that is not valid gives no fields.
 *
 * Without a project_id the trace is the bare trace id, which Google prefers. With one it is the resource name
 * "projects/<project_id>/traces/<trace id>", which Google calls the legacy format and which names the project the trace
 * belongs to.
 *
 * See https://cloud.google.com/trace/docs/trace-log-integration and
 * https://cloud.google.com/logging/docs/structured-logging
 */
[[nodiscard]] inline fields gcp_trace_fields(const trace_context &ctx, std::string_view project_id = {})
{
    fields f;
    if (ctx.valid())
    {
        std::string trace;
        if (!project_id.empty())
        {
            trace.append("projects/").append(project_id).append("/traces/");
        }
        const auto id = jspdlog::detail::lower_hex(ctx.trace_id);
        trace.append(id.data(), id.size());
        f.insert("logging.googleapis.com/trace", trace);
        jspdlog::detail::insert_hex(f, "logging.googleapis.com/spanId", ctx.span_id);
        f.insert("logging.googleapis.com/trace_sampled", (ctx.trace_flags & 0x01U) != 0);
    }
    return f;
}

/**
 * @brief The trace context as Datadog reads it from the logs of an OpenTelemetry or W3C context: trace_id, the whole
 * 128-bit id as 32 lowercase hex digits, and span_id as 16. Datadog needs no flags. A context that is not valid gives
 * no fields.
 *
 * See https://docs.datadoghq.com/tracing/other_telemetry/connect_logs_and_traces/opentelemetry/
 */
[[nodiscard]] inline fields datadog_trace_fields(const trace_context &ctx)
{
    return jspdlog::trace_fields(ctx, {"trace_id", "span_id", std::nullopt});
}

} // namespace presets

/** @brief Where and how the error handler made by make_error_handler reports. */
struct error_report_options
{
    /**
     * @brief Keys and time format of the report line written to stream, the process and thread keys included. A sink
     * writes the report with the options of its own formatter, so these do not apply to it.
     */
    json_options format{};
    /**
     * @brief A sink to write the report to. It must not be a sink of the logger that fails. Null writes to stream. The
     * sink writes the line with its own formatter, so install a json_formatter on it with install_json_formatter.
     */
    spdlog::sink_ptr sink;
    /** @brief Where the line goes when sink is null. When both are null, reports are discarded. */
    std::FILE *stream = stderr;
    /** @brief Reports closer together than this are counted and dropped, as spdlog's default handler does. */
    std::chrono::milliseconds min_interval = std::chrono::seconds{1};
    /**
     * @brief Key of the number of dropped reports, which the report after them carries, to stream and to a sink alike.
     *
     * make_error_handler throws std::invalid_argument when it is one of the reserved_keys of format, which keeps the
     * line written to stream free of duplicates. It cannot see the options of a sink. A debug build reports a key that
     * is reserved there through the check that a json_formatter makes of every line.
     */
    std::string dropped_key = "dropped";
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief What an error handler keeps and does, shared by every copy of the handler and guarded by its own mutex. */
class error_reporter
{
public:
    /** @brief Creates the state for one handler. */
    error_reporter(std::string logger_name, error_report_options options)
        : formatter_(options.format), name_(std::move(logger_name)), options_(std::move(options))
    {
        std::string dropped;
        append_json_quoted(dropped, options_.dropped_key);
        // Compared as written, as reserved_keys gives them.
        const std::string_view written{dropped.data() + 1, dropped.size() - 2};
        for (const std::string &key : reserved_keys(options_.format))
        {
            if (key == written)
            {
                duplicate_option_key(options_.dropped_key);
            }
        }
        dropped_field_ = ',' + dropped + ':';
    }

    /** @brief Writes one report, or counts it as dropped when the last one was too recent. */
    void report(const std::string &what)
    {
        const std::scoped_lock lock(mutex_);
        const auto now = std::chrono::steady_clock::now();
        if (reported_ && now - last_ < options_.min_interval)
        {
            ++dropped_;
            return;
        }
        reported_ = true;
        last_ = now;
        // This report counts as dropped until it is written, so one that throws is carried by the next report.
        const std::size_t earlier = dropped_++;
        spdlog::memory_buf_t payload;
        write_payload(
            payload,
            process_token(),
            KIND_MESSAGE,
            [&](spdlog::memory_buf_t &out) {
                const std::size_t bound_end = out.size(); // nothing is bound
                if (earlier > 0)
                {
                    append(out, dropped_field_);
                    append_int(out, earlier);
                }
                return bound_end;
            },
            [](spdlog::memory_buf_t & /*exception*/) {}
        );
        append_json_quoted(payload, what);
        const spdlog::details::log_msg msg(
            spdlog::string_view_t(name_.data(), name_.size()),
            level::err,
            spdlog::string_view_t(payload.data(), payload.size())
        );
        if (options_.sink)
        {
            options_.sink->log(msg);
            dropped_ = 0;
            return;
        }
        if (options_.stream == nullptr)
        {
            dropped_ = 0;
            return;
        }
        spdlog::memory_buf_t line;
        formatter_.format(msg, line);
        if (line.size() == 0 || line.data()[line.size() - 1] != '\n')
        {
            line.push_back('\n');
        }
        // Nothing to do when the stream fails: there is nowhere left to report it.
        static_cast<void>(std::fwrite(line.data(), 1, line.size(), options_.stream));
        static_cast<void>(std::fflush(options_.stream));
        dropped_ = 0;
    }

private:
    /** @brief Serializes reports from several threads. It is not an spdlog mutex, so a report never waits on spdlog. */
    std::mutex mutex_;
    /** @brief Writes the line to a stream. */
    json_formatter formatter_;
    /** @brief The logger name of the report. */
    std::string name_;
    /** @brief The options the handler was made with. */
    error_report_options options_;
    /** @brief The dropped key as a field starts: a comma, the quoted key and a colon. */
    std::string dropped_field_;
    /** @brief When the last report was written. */
    std::chrono::steady_clock::time_point last_;
    /** @brief Whether a report was written, so the first one is never dropped. */
    bool reported_ = false;
    /** @brief The reports dropped since the last one that was written. */
    std::size_t dropped_ = 0;
};
} // namespace detail

/**
 * @brief Returns an spdlog error handler that writes each error as one JSON line, never through a logger, so it cannot
 * recurse or deadlock when the failing sink fails again. It does not throw: if the report itself fails, it writes a
 * short plain-text line to stderr. Install it with spdlog::logger::set_error_handler, or in the config of an spdlog v2
 * async_sink.
 *
 * A report is a payload with the token of the module that makes the handler, so a report sink must be one that this
 * module owns, as json_logger describes.
 *
 * Reports closer together than min_interval are not written; the next one carries their number under
 * error_report_options::dropped_key. The state lives in the returned handler and its copies, which share it, so there
 * is no global state. A thread-pool worker or async_sink thread may call the handler, and a mutex of its own serializes
 * them. Making the handler throws std::invalid_argument when the options of the report would write a key twice, the
 * dropped key included.
 *
 * @code
 * logger.spdlog_logger()->set_error_handler(jspdlog::make_error_handler(logger.name()));
 * // {"timestamp":"...","logger":"app","level":"error","dropped":3,"message":"Failed writing to file ..."}
 * @endcode
 */
inline spdlog::err_handler make_error_handler(std::string logger_name, error_report_options options = {})
{
    const auto state = std::make_shared<detail::error_reporter>(std::move(logger_name), std::move(options));
    return [state](const std::string &what) noexcept {
#if JSPDLOG_HAS_EXCEPTIONS
        try
        {
            state->report(what);
        }
        catch (...)
        {
            // Last resort: a failure while reporting must not leave the logging call, nor log again.
            static_cast<void>(std::fputs("jspdlog: the error handler failed\n", stderr));
        }
#else
        state->report(what);
#endif
    };
}

} // namespace jspdlog

#ifndef JSPDLOG_ACTIVE_LEVEL
/**
 * @brief The lowest level that the JSPDLOG_* macros keep, one of the SPDLOG_LEVEL_* values from trace (0) to off (6).
 *
 * A macro below it is removed at compile time: its arguments are type-checked but never run, and optimizing compilers
 * emit nothing for it. Define it before including jspdlog, for example as a compile definition of a release build.
 * It is independent of SPDLOG_ACTIVE_LEVEL, which jspdlog does not read, and only the macros read it, so translation
 * units with different values link together without violating the one definition rule.
 */
#define JSPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE
#endif

// Unique local names, so a macro inside a lazy value of another macro does not shadow the outer one. __COUNTER__ gives
// each macro its own name, also when both are on one line, where GCC's -Wshadow would report a shared one. Clang
// versions with -Wc2y-extensions report __COUNTER__ under -Wpedantic, and a pragma in the macro cannot cover a nested
// macro, whose __COUNTER__ is expanded with the arguments of the outer one. They use __LINE__: Clang reports the
// shadowing of a local that the lambda does not capture only under -Wshadow-uncaptured-local, which -Wshadow does not
// include.
#if defined(__clang__) && defined(__has_warning)
#if __has_warning("-Wc2y-extensions")
#define JSPDLOG_DETAIL_UNIQUE __LINE__
#endif
#endif
#ifndef JSPDLOG_DETAIL_UNIQUE
#define JSPDLOG_DETAIL_UNIQUE __COUNTER__
#endif
#define JSPDLOG_DETAIL_CAT2(a, b) a##b
#define JSPDLOG_DETAIL_CAT(a, b) JSPDLOG_DETAIL_CAT2(a, b)

// MSVC reports a condition that is constant once the level is known (C4127), which is the point of these macros, and
// the code it guards as unreachable (C4702).
#ifdef _MSC_VER
#define JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION __pragma(warning(push)) __pragma(warning(disable : 4127 4702))
#define JSPDLOG_DETAIL_END_CONSTANT_CONDITION __pragma(warning(pop))
#else
#define JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION
#define JSPDLOG_DETAIL_END_CONSTANT_CONDITION
#endif

// A macro and not a function: a function whose body depends on JSPDLOG_ACTIVE_LEVEL would differ between translation
// units compiled with different values, which violates the one definition rule.
#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_TRACE
#define JSPDLOG_DETAIL_ENABLED(lvl) true
#else
#define JSPDLOG_DETAIL_ENABLED(lvl) (static_cast<int>(lvl) >= JSPDLOG_ACTIVE_LEVEL)
#endif

// The logger and the level are evaluated once. Nothing else in the call runs unless the level is on, or the spdlog v1
// backtrace stores the call.
#define JSPDLOG_DETAIL_LOG(id, logger, lvl, ...)                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION                                                                        \
        const ::jspdlog::level JSPDLOG_DETAIL_CAT(jspdlog_level_, id) = (lvl);                                         \
        const auto &JSPDLOG_DETAIL_CAT(jspdlog_logger_, id) =                                                          \
            ::jspdlog::detail::logger_access::keep((logger), JSPDLOG_DETAIL_CAT(jspdlog_level_, id));                  \
        if (JSPDLOG_DETAIL_ENABLED(JSPDLOG_DETAIL_CAT(jspdlog_level_, id)) &&                                          \
            ::jspdlog::detail::logger_access::processes(                                                               \
                JSPDLOG_DETAIL_CAT(jspdlog_logger_, id), JSPDLOG_DETAIL_CAT(jspdlog_level_, id)                        \
            ))                                                                                                         \
        {                                                                                                              \
            JSPDLOG_DETAIL_CAT(jspdlog_logger_, id).log(JSPDLOG_DETAIL_CAT(jspdlog_level_, id), __VA_ARGS__);          \
        }                                                                                                              \
        JSPDLOG_DETAIL_END_CONSTANT_CONDITION                                                                          \
    } while (false)

// A level below JSPDLOG_ACTIVE_LEVEL: the call is type-checked and its arguments count as used, but it never runs.
// This is if (false) and not an empty statement, so a variable that only logging uses does not become unused.
#define JSPDLOG_DETAIL_REMOVED(logger, lvl, ...)                                                                       \
    do                                                                                                                 \
    {                                                                                                                  \
        JSPDLOG_DETAIL_BEGIN_CONSTANT_CONDITION                                                                        \
        if (false)                                                                                                     \
        {                                                                                                              \
            (logger).log(lvl, __VA_ARGS__);                                                                            \
        }                                                                                                              \
        JSPDLOG_DETAIL_END_CONSTANT_CONDITION                                                                          \
    } while (false)

/**
 * @brief Logs through a json_logger at a level that may be a variable, evaluating nothing else when it is off.
 *
 * The logger is a json_logger, or what json_logger::at returns. The arguments after the level are anything that
 * json_logger::log takes: a format string and its arguments, a runtime string, or a braced list of fields with or
 * without a message. None of them is evaluated when the level is below JSPDLOG_ACTIVE_LEVEL, or below the logger's
 * level without spdlog v1's backtrace enabled, which stores such calls. So use it for format arguments that are costly
 * to build. The logger and the level are evaluated once. The macro is a statement. The recorded source line is the line
 * of the macro, or the call site given to at.
 *
 * @code
 * JSPDLOG_LOG(logger, level, {"plan", explain(q)}, "planned {}", describe(q));
 * JSPDLOG_INFO(logger.at(where), "called from there");
 * @endcode
 */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_LOG(logger, lvl, ...) JSPDLOG_DETAIL_LOG(JSPDLOG_DETAIL_UNIQUE, logger, lvl, __VA_ARGS__)

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_TRACE
/** @brief Like JSPDLOG_LOG at the trace level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above trace. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_TRACE(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::trace, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_TRACE(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::trace, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_DEBUG
/** @brief Like JSPDLOG_LOG at the debug level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above debug. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_DEBUG(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::debug, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_DEBUG(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::debug, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_INFO
/** @brief Like JSPDLOG_LOG at the info level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above info. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_INFO(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::info, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_INFO(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::info, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_WARN
/** @brief Like JSPDLOG_LOG at the warn level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above warn. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_WARN(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::warn, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_WARN(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::warn, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_ERROR
/** @brief Like JSPDLOG_LOG at the error level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above error. */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_ERROR(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::err, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_ERROR(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::err, __VA_ARGS__)
#endif

#if JSPDLOG_ACTIVE_LEVEL <= SPDLOG_LEVEL_CRITICAL
/**
 * @brief Like JSPDLOG_LOG at the critical level, and removed at compile time when JSPDLOG_ACTIVE_LEVEL is above
 * critical.
 */
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_CRITICAL(logger, ...) JSPDLOG_LOG(logger, ::jspdlog::level::critical, __VA_ARGS__)
#else
// NOLINTNEXTLINE(cppcoreguidelines-macro-usage): the arguments must not be evaluated when the level is off
#define JSPDLOG_CRITICAL(logger, ...) JSPDLOG_DETAIL_REMOVED(logger, ::jspdlog::level::critical, __VA_ARGS__)
#endif
