// Target 4: foreign_payload. Payloads logged straight on the underlying spdlog::logger, as third-party code would,
// including prefixes of the payload token. Anything that is not a payload of this process must end up escaped inside
// the message field, whatever it looks like. This is the injection test for the payload protocol. A payload with the
// real token and a damaged rest must not make the formatter read out of bounds, whatever sizes it carries.

// A fuzzed payload may repeat a reserved key. The check for that still runs, because it walks the fields, but it must
// not abort a debug build.
#define JSPDLOG_ASSERT(cond, msg) static_cast<void>(cond)

#include "fuzz_support.h"

namespace
{

constexpr std::string_view HEADER = R"({"logger":"t","level":"info")";

// The protocol, written out independently of the header: token, the version byte 3, two sizes of eight lowercase hex
// digits each (the fields, the exception section), then the fields (empty, or each entry starting with a comma), the
// exception section (empty, null, or one to nine exceptions) and the message (empty, or a quoted string). An exception
// is a string for the type, then null or a string for the message. After a message that is a string there can be a
// code, an integer without a plus sign, leading zeros or a negative zero that fits an int, and then a string for the
// category. The code and the category come together or not at all.
struct validated
{
    bool ours = false;
    std::string_view fields;
    // The exception object as the formatter writes it with the default keys, empty without an exception.
    std::string exception;
    std::string_view message;
};

// Takes a quoted string or null from the front of text, or nothing.
std::string_view take_value(std::string_view &text)
{
    std::size_t end = 0;
    if (text.substr(0, 4) == "null")
    {
        end = 4;
    }
    else if (!text.empty() && text.front() == '"')
    {
        for (std::size_t i = 1; i < text.size(); ++i)
        {
            if (text[i] == '\\')
            {
                ++i;
            }
            else if (text[i] == '"')
            {
                end = i + 1;
                break;
            }
        }
    }
    const std::string_view value = text.substr(0, end);
    text.remove_prefix(end);
    return value;
}

// Takes a code from the front of text. Returns false if text starts with a digit or a minus sign but what follows is
// not a code. The code is empty if text starts with anything else.
bool take_code(std::string_view &text, std::string_view &code)
{
    code = {};
    if (text.empty() || !(text.front() == '-' || (text.front() >= '0' && text.front() <= '9')))
    {
        return true;
    }
    const bool negative = text.front() == '-';
    std::size_t i = negative ? 1 : 0;
    const std::size_t first_digit = i;
    long long magnitude = 0;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i)
    {
        magnitude = (magnitude * 10) + (text[i] - '0');
        if (magnitude > 2147483648LL)
        {
            return false; // beyond int either way
        }
    }
    const std::size_t digits = i - first_digit;
    const bool leading_zero = digits > 1 && text[first_digit] == '0';
    const bool negative_zero = negative && magnitude == 0;
    const bool too_big = negative ? magnitude > 2147483648LL : magnitude > 2147483647LL;
    if (digits == 0 || leading_zero || negative_zero || too_big)
    {
        return false;
    }
    code = text.substr(0, i);
    text.remove_prefix(i);
    return true;
}

// The object that a section stands for, or nothing when it is not a section.
std::optional<std::string> exception_object(std::string_view section)
{
    if (section.empty() || section == "null")
    {
        return std::string{section};
    }
    std::string object;
    int pairs = 0;
    while (!section.empty())
    {
        const std::string_view type = take_value(section);
        const std::string_view message = take_value(section);
        if (++pairs > 9 || type.empty() || type.front() != '"' || message.empty())
        {
            return std::nullopt;
        }
        std::string_view code;
        std::string_view category;
        if (message != "null")
        {
            if (!take_code(section, code))
            {
                return std::nullopt;
            }
            if (!code.empty())
            {
                category = take_value(section);
                if (category.empty() || category.front() != '"')
                {
                    return std::nullopt;
                }
            }
        }
        object += pairs > 1 ? R"(,"cause":{"type":)" : R"({"type":)";
        object += type;
        if (message != "null")
        {
            object += R"(,"message":)";
            object += message;
        }
        if (!code.empty())
        {
            object += R"(,"code":)";
            object += code;
            object += R"(,"category":)";
            object += category;
        }
    }
    object.append(static_cast<std::size_t>(pairs), '}');
    return object;
}

validated validate(std::string_view p, std::string_view token)
{
    static constexpr std::size_t HEADER_SIZE = 32 + 1 + (2 * 8);
    if (p.size() < HEADER_SIZE || p.substr(0, token.size()) != token || p[32] != '3')
    {
        return {};
    }
    std::size_t sizes[2] = {0, 0}; // eight hex digits fit every std::size_t
    for (std::size_t i = 0; i < 2 * 8; ++i)
    {
        const char c = p[33 + i];
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        if (!(digit || lower))
        {
            return {};
        }
        sizes[i / 8] = (sizes[i / 8] * 16) + static_cast<std::size_t>(digit ? c - '0' : c - 'a' + 10);
    }
    const std::string_view rest = p.substr(HEADER_SIZE);
    const std::size_t fields_size = sizes[0];
    const std::size_t exception_size = sizes[1];
    // One at a time, so that two large sizes cannot overflow.
    if (fields_size > rest.size() || exception_size > rest.size() - fields_size)
    {
        return {};
    }
    const std::string_view fields = rest.substr(0, fields_size);
    const std::string_view message = rest.substr(fields_size + exception_size);
    const bool fields_ok = fields.empty() || fields.front() == ',';
    const bool message_ok = message.empty() || (message.size() >= 2 && message.front() == '"' && message.back() == '"');
    std::optional<std::string> exception = exception_object(rest.substr(fields_size, exception_size));
    if (!fields_ok || !message_ok || !exception)
    {
        return {};
    }
    return {true, fields, std::move(*exception), message};
}

} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): libFuzzer requires this name
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    fuzz::reader r(fuzz::as_text(data, size));
    const fuzz::harness h("t", fuzz::deterministic_options());

    // The first byte picks a prefix family, the rest is the payload tail.
    const auto &token = jspdlog::detail::process_token();
    const std::string_view token_view{token.data(), token.size()};
    std::string payload;
    const unsigned family = r.byte() % 4U;
    switch (family)
    {
    case 0: // arbitrary bytes
        break;
    case 1: // a proper prefix of the token
        payload.assign(token.data(), r.byte() % token.size());
        break;
    case 2: // the real token, then a fuzzed header
        payload.assign(token.data(), token.size());
        break;
    default: // the fixed part, with a wrong random part
        payload.assign("jspdlog:");
        break;
    }
    payload += r.rest();

    h.sink->lines.clear();
    h.logger.spdlog_logger()->info(payload);
    FUZZ_CHECK(h.sink->lines.size() == 1);
    const std::string &line = h.sink->lines.front();

    const validated v = validate(payload, token_view);
    // Only the real token makes a payload ours. Any family can contain it: libFuzzer learns the token from the
    // comparisons the formatter makes and splices it into any input. So ours is decided by the payload alone.
    if (v.ours)
    {
        // The fragments are spliced in, because jspdlog trusts its own payloads, so the line is valid JSON only when
        // the fragments are. Only the splicing is checked: the exception goes under the error key after the fields.
        std::string expected{HEADER};
        expected += v.fields;
        if (!v.exception.empty())
        {
            expected += ",\"error\":";
            expected += v.exception;
        }
        if (!v.message.empty())
        {
            expected += ",\"message\":";
            expected += v.message;
        }
        expected += "}\n";
        FUZZ_CHECK(line == expected);
        return 0;
    }

    // Not ours: the whole payload is the message and nothing else is added.
    static constexpr std::string_view PREFIX = R"({"logger":"t","level":"info","message":)";
    FUZZ_CHECK(line.size() >= PREFIX.size() + 3);
    FUZZ_CHECK(line.compare(0, PREFIX.size(), PREFIX) == 0);
    FUZZ_CHECK(line.compare(line.size() - 2, 2, "}\n") == 0);
    const std::string_view quoted = std::string_view{line}.substr(PREFIX.size(), line.size() - PREFIX.size() - 2);
    const std::string expected_message = fuzz::written_text(payload);
    FUZZ_CHECK(fuzz::decode_json_string_or_abort(quoted) == expected_message);
    fuzz::check_shape(line, "\n");
    const fuzz::ojson parsed = fuzz::parse_line(line, "\n");
    FUZZ_CHECK((fuzz::keys_of(parsed) == std::vector<std::string>{"logger", "level", "message"}));
    FUZZ_CHECK(parsed.at("message") == fuzz::ojson(expected_message));
    return 0;
}
