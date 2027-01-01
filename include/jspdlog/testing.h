/**
 * @file
 * @brief A logger that keeps its lines in memory, so that tests can check what code logs.
 *
 * Give the code under test a logger from jspdlog::testing::make_capture_logger, then compare the lines of its
 * capture_sink with what you expect. The default options leave out the header fields that change from run to run, so
 * you can compare whole lines.
 *
 * To look at single values without a JSON library, value_of, string_of, keys_of and duplicate_keys read the top-level
 * keys of one line. They throw std::invalid_argument for text that is not one JSON object.
 *
 * @code
 * #include <jspdlog/testing.h>
 *
 * TEST_CASE("checkout logs the order id")
 * {
 *     auto [log, sink] = jspdlog::testing::make_capture_logger();
 *     checkout(log, order{42});
 *     CHECK(sink->last() == R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})");
 * }
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/base_sink.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace jspdlog::testing
{

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/**
 * @brief Calls visit with every top-level field of a JSON object line, in order.
 *
 * Each field is a jspdlog::detail::field_entry. Throws std::invalid_argument if the line is not an object, or if text
 * is left that does not read as a field. Without that check, a line of a sink with the wrong formatter would look like
 * an object without keys.
 */
template <typename Visit>
void for_each_field(std::string_view line, const Visit &visit)
{
    if (line.size() < 2 || line.front() != '{' || line.back() != '}')
    {
        throw std::invalid_argument("jspdlog::testing: the line is not a JSON object");
    }
    const std::string inside = "," + std::string(line.substr(1, line.size() - 2));
    if (inside.size() == 1)
    {
        return; // {}
    }
    std::string_view rest = inside;
    jspdlog::detail::field_entry entry;
    while (jspdlog::detail::next_field(rest, entry))
    {
        visit(entry);
    }
    if (!rest.empty())
    {
        throw std::invalid_argument("jspdlog::testing: the line is not a JSON object that jspdlog could have written");
    }
}

/** @brief The key of a field as the line has it, without its quotes. */
inline std::string_view key_text(const jspdlog::detail::field_entry &entry)
{
    return entry.key.substr(1, entry.key.size() - 2);
}

/**
 * @brief The value of the four hex digits at at, in either case, or -1 when the text has no four hex digits there.
 * at is at most the size of text.
 */
inline long hex4(std::string_view text, std::size_t at) noexcept
{
    static constexpr std::size_t DIGITS = 4;
    static constexpr long TEN = 10;
    static constexpr long BASE = 16;
    if (text.size() - at < DIGITS)
    {
        return -1;
    }
    long value = 0;
    for (std::size_t i = at; i < at + DIGITS; ++i)
    {
        const char c = text[i];
        long digit = 0;
        if (c >= '0' && c <= '9')
        {
            digit = c - '0';
        }
        else if (c >= 'a' && c <= 'f')
        {
            digit = c - 'a' + TEN;
        }
        else if (c >= 'A' && c <= 'F')
        {
            digit = c - 'A' + TEN;
        }
        else
        {
            return -1;
        }
        value = (value * BASE) + digit;
    }
    return value;
}

/** @brief Appends a code point of at most U+10FFFF as UTF-8. */
inline void append_utf8(std::string &out, unsigned long cp)
{
    static constexpr unsigned long ONE_BYTE_END = 0x80U;
    static constexpr unsigned long TWO_BYTE_END = 0x800U;
    static constexpr unsigned long THREE_BYTE_END = 0x10000U;
    static constexpr unsigned long TWO_BYTE_LEAD = 0xC0U;
    static constexpr unsigned long THREE_BYTE_LEAD = 0xE0U;
    static constexpr unsigned long FOUR_BYTE_LEAD = 0xF0U;
    static constexpr unsigned long CONTINUATION = 0x80U;
    static constexpr unsigned long SIX_BITS = 0x3FU;
    static constexpr unsigned BITS = 6U; // the payload bits of a continuation byte
    const auto byte = [&out](unsigned long b) { out.push_back(static_cast<char>(static_cast<unsigned char>(b))); };
    if (cp < ONE_BYTE_END)
    {
        byte(cp);
    }
    else if (cp < TWO_BYTE_END)
    {
        byte(TWO_BYTE_LEAD | (cp >> BITS));
        byte(CONTINUATION | (cp & SIX_BITS));
    }
    else if (cp < THREE_BYTE_END)
    {
        byte(THREE_BYTE_LEAD | (cp >> (2 * BITS)));
        byte(CONTINUATION | ((cp >> BITS) & SIX_BITS));
        byte(CONTINUATION | (cp & SIX_BITS));
    }
    else
    {
        byte(FOUR_BYTE_LEAD | (cp >> (3 * BITS)));
        byte(CONTINUATION | ((cp >> (2 * BITS)) & SIX_BITS));
        byte(CONTINUATION | ((cp >> BITS) & SIX_BITS));
        byte(CONTINUATION | (cp & SIX_BITS));
    }
}

/**
 * @brief Decodes a JSON string literal into UTF-8, or returns an empty optional when it is not valid JSON.
 *
 * quoted is one whole literal, with both quotes, as skip_string found it. Raw control characters, unknown escapes,
 * short \\u escapes and surrogates that do not form a pair are invalid JSON. Other bytes are copied unchanged, so text
 * that is not UTF-8 stays as it was.
 */
inline std::optional<std::string> decode_json_string(std::string_view quoted)
{
    static constexpr unsigned FIRST_PRINTABLE = 0x20U;    // Bytes below this must be escaped in JSON.
    static constexpr std::size_t UNICODE_ESCAPE_SIZE = 6; // a backslash, u and four hex digits
    static constexpr long HIGH_SURROGATE_FIRST = 0xD800;
    static constexpr long LOW_SURROGATE_FIRST = 0xDC00;
    static constexpr long LOW_SURROGATE_LAST = 0xDFFF;
    static constexpr unsigned long SUPPLEMENTARY_FIRST = 0x10000U;
    static constexpr unsigned SURROGATE_BITS = 10U;
    std::string out;
    out.reserve(quoted.size());
    const std::size_t end = quoted.size() - 1; // the closing quote
    std::size_t at = 1;
    while (at < end)
    {
        const char c = quoted[at];
        if (static_cast<unsigned char>(c) < FIRST_PRINTABLE)
        {
            return std::nullopt;
        }
        if (c != '\\')
        {
            out.push_back(c);
            ++at;
            continue;
        }
        // skip_string never ends a literal inside an escape, so the escaped character is before the closing quote.
        const char escaped = quoted[at + 1];
        at += 2;
        switch (escaped)
        {
        case '"':
        case '\\':
        case '/':
            out.push_back(escaped);
            continue;
        case 'b':
            out.push_back('\b');
            continue;
        case 'f':
            out.push_back('\f');
            continue;
        case 'n':
            out.push_back('\n');
            continue;
        case 'r':
            out.push_back('\r');
            continue;
        case 't':
            out.push_back('\t');
            continue;
        case 'u':
            break;
        default:
            return std::nullopt;
        }
        const long unit = hex4(quoted.substr(0, end), at);
        if (unit < 0 || (unit >= LOW_SURROGATE_FIRST && unit <= LOW_SURROGATE_LAST))
        {
            return std::nullopt;
        }
        at += UNICODE_ESCAPE_SIZE - 2;
        if (unit < HIGH_SURROGATE_FIRST || unit > LOW_SURROGATE_LAST)
        {
            append_utf8(out, static_cast<unsigned long>(unit));
            continue;
        }
        // A high surrogate, which needs a low one right after it.
        const long low = quoted[at] == '\\' && quoted[at + 1] == 'u' ? hex4(quoted.substr(0, end), at + 2) : -1;
        if (low < LOW_SURROGATE_FIRST || low > LOW_SURROGATE_LAST)
        {
            return std::nullopt;
        }
        at += UNICODE_ESCAPE_SIZE;
        append_utf8(
            out,
            SUPPLEMENTARY_FIRST + (static_cast<unsigned long>(unit - HIGH_SURROGATE_FIRST) << SURROGATE_BITS) +
                static_cast<unsigned long>(low - LOW_SURROGATE_FIRST)
        );
    }
    return out;
}

} // namespace detail

/**
 * @brief The JSON text of a top-level value, or an empty optional if the line has no such key.
 *
 * A number is 42, and a string keeps its quotes and escapes. The key is compared as the line has it, with its escapes.
 * A repeated key gives its first value.
 *
 * @throws std::invalid_argument if the line is not a JSON object.
 *
 * @code
 * CHECK(jspdlog::testing::value_of(sink->last(), "port") == "8080");
 * @endcode
 */
[[nodiscard]] inline std::optional<std::string> value_of(std::string_view line, std::string_view key)
{
    std::optional<std::string> found;
    detail::for_each_field(line, [&](const jspdlog::detail::field_entry &entry) {
        if (found || detail::key_text(entry) != key)
        {
            return;
        }
        // The text is ,"key":value. The value can have white space around it, which raw JSON allows.
        std::string_view value = entry.text.substr(entry.key.size() + 2);
        const auto is_space = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; };
        while (!value.empty() && is_space(value.front()))
        {
            value.remove_prefix(1);
        }
        while (!value.empty() && is_space(value.back()))
        {
            value.remove_suffix(1);
        }
        found = std::string(value);
    });
    return found;
}

/**
 * @brief The text of a top-level string value, without quotes and with its escapes decoded, or an empty optional if the
 * line has no such key.
 *
 * Keys are looked up as in value_of. For a nested string, read the object with value_of first.
 *
 * @throws std::invalid_argument if the line is not a JSON object, or if the value is not a valid JSON string, such as a
 * number or null. So a test that expects a string fails at the call.
 *
 * @code
 * CHECK(jspdlog::testing::string_of(sink->last(), "path") == "C:\\logs\\app.log");
 * CHECK(jspdlog::testing::string_of(*jspdlog::testing::value_of(sink->last(), "source"), "file") == "main.cpp");
 * @endcode
 */
[[nodiscard]] inline std::optional<std::string> string_of(std::string_view line, std::string_view key)
{
    std::optional<std::string> value = value_of(line, key);
    if (!value)
    {
        return std::nullopt;
    }
    std::optional<std::string> decoded;
    // value_of never gives an empty value, and a value that starts with a quote is one whole string literal.
    if (value->front() == '"')
    {
        decoded = detail::decode_json_string(*value);
    }
    if (!decoded)
    {
        throw std::invalid_argument(
            "jspdlog::testing: the value of \"" + std::string(key) + "\" is not a valid JSON string: " + *value
        );
    }
    return decoded;
}

/**
 * @brief The top-level keys of a line in order, as the line has them, without quotes. A repeated key is listed each
 * time.
 *
 * @throws std::invalid_argument if the line is not a JSON object.
 */
[[nodiscard]] inline std::vector<std::string> keys_of(std::string_view line)
{
    std::vector<std::string> keys;
    detail::for_each_field(line, [&](const jspdlog::detail::field_entry &entry) {
        keys.emplace_back(detail::key_text(entry));
    });
    return keys;
}

/**
 * @brief The top-level keys that a line has more than once, each listed once, in the order of its first repeat.
 *
 * stable_options ends the program on a repeated key, so this is for options without its on_duplicate_key.
 *
 * @throws std::invalid_argument if the line is not a JSON object.
 */
[[nodiscard]] inline std::vector<std::string> duplicate_keys(std::string_view line)
{
    std::vector<std::string> seen;
    std::vector<std::string> repeated;
    detail::for_each_field(line, [&](const jspdlog::detail::field_entry &entry) {
        const std::string key(detail::key_text(entry));
        if (std::find(repeated.begin(), repeated.end(), key) != repeated.end())
        {
            return;
        }
        if (std::find(seen.begin(), seen.end(), key) != seen.end())
        {
            repeated.push_back(key);
        }
        else
        {
            seen.push_back(key);
        }
    });
    return repeated;
}

/**
 * @brief A sink that keeps every formatted line in memory, without the line ending.
 *
 * make_capture_logger gives it a json_formatter. A sink that you create yourself gets one from a json_logger
 * constructor or from install_json_formatter. Every member can be called while other threads log.
 */
class capture_sink : public spdlog::sinks::base_sink<std::mutex>
{
public:
    /** @brief A copy of the lines, oldest first. */
    [[nodiscard]] std::vector<std::string> lines() const
    {
        const std::scoped_lock lock(lines_mutex_);
        return lines_;
    }

    /** @brief The newest line, or an empty string when there is none. */
    [[nodiscard]] std::string last() const
    {
        const std::scoped_lock lock(lines_mutex_);
        return lines_.empty() ? std::string{} : lines_.back();
    }

    /**
     * @brief A copy of the lines whose message is exactly the given text, oldest first.
     *
     * Pass the message key of the preset in use, such as body for otel. Only the top level of a line is searched.
     *
     * @throws std::invalid_argument if a line is not a JSON object.
     */
    [[nodiscard]] std::vector<std::string>
    lines_with(std::string_view message, std::string_view message_key = "message") const
    {
        std::string quoted;
        jspdlog::detail::append_json_quoted(quoted, message);
        std::vector<std::string> matching;
        for (std::string &line : lines())
        {
            if (value_of(line, message_key) == quoted)
            {
                matching.push_back(std::move(line));
            }
        }
        return matching;
    }

    /** @brief Removes every line. */
    void clear()
    {
        const std::scoped_lock lock(lines_mutex_);
        lines_.clear();
    }

protected:
    /** @brief Formats and keeps one line. */
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        std::string line(formatted.data(), formatted.size());
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
        {
            line.pop_back();
        }
        const std::scoped_lock lock(lines_mutex_);
        lines_.push_back(std::move(line));
    }

    /** @brief Nothing to flush. */
    void flush_() override {}

private:
    /** @brief Guards lines_. It is separate from the mutex of base_sink, which a const member cannot lock. */
    mutable std::mutex lines_mutex_;
    /** @brief The lines, oldest first. */
    std::vector<std::string> lines_;
};

/**
 * @brief The default json_options without the timestamp, process and thread, which change from run to run, and with
 * terminate_on_duplicate_key.
 *
 * So a test ends when the code under test writes a line with a key twice. Clear on_duplicate_key to allow such lines.
 */
[[nodiscard]] inline json_options stable_options()
{
    json_options options;
    options.timestamp.key = std::nullopt;
    options.process_key = std::nullopt;
    options.thread_key = std::nullopt;
    options.on_duplicate_key = terminate_on_duplicate_key;
    return options;
}

/** @brief A logger and the sink that keeps its lines, as make_capture_logger returns them. */
struct capture
{
    json_logger logger;
    std::shared_ptr<capture_sink> sink;
};

/**
 * @brief Returns a logger at level trace, so that it writes every call, together with a new capture_sink.
 *
 * @throws std::invalid_argument if the options would write a key twice, or contain a key that escaping would change.
 */
[[nodiscard]] inline capture
make_capture_logger(std::string name = "test", const json_options &options = stable_options())
{
    auto sink = std::make_shared<capture_sink>();
    json_logger logger(std::move(name), sink, options);
    logger.set_level(level::trace);
    return {std::move(logger), std::move(sink)};
}

} // namespace jspdlog::testing
