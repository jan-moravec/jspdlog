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

// The protocol, written out independently of the header: token, a kind of G (no message) or N (a message), three
// sizes of eight lowercase hex digits each (the fields, the part of them before the exception, the exception section),
// then the fields (empty, or each entry starting with a comma), the exception section (empty, null, or one to nine
// pairs of a string and a string or null) and the message (empty, or a quoted string).
struct validated
{
    bool ours = false;
    std::string_view fields;
    std::size_t split = 0;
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
        object += pairs > 1 ? R"(,"cause":{"type":)" : R"({"type":)";
        object += type;
        if (message != "null")
        {
            object += R"(,"message":)";
            object += message;
        }
    }
    object.append(static_cast<std::size_t>(pairs), '}');
    return object;
}

validated validate(std::string_view p, std::string_view token)
{
    static constexpr std::size_t HEADER_SIZE = 32 + 1 + (3 * 8);
    if (p.size() < HEADER_SIZE || p.substr(0, token.size()) != token)
    {
        return {};
    }
    const char kind = p[32];
    std::size_t sizes[3] = {0, 0, 0}; // eight hex digits fit every std::size_t
    for (std::size_t i = 0; i < 3 * 8; ++i)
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
    const std::size_t split = sizes[1];
    const std::size_t exception_size = sizes[2];
    // One at a time, so that two large sizes cannot overflow.
    if (fields_size > rest.size() || exception_size > rest.size() - fields_size || split > fields_size)
    {
        return {};
    }
    const std::string_view fields = rest.substr(0, fields_size);
    const std::string_view message = rest.substr(fields_size + exception_size);
    const bool kind_ok = (kind == 'G' && message.empty()) || (kind == 'N' && !message.empty());
    const bool fields_ok = fields.empty() || fields.front() == ',';
    const bool message_ok = message.empty() || (message.size() >= 2 && message.front() == '"' && message.back() == '"');
    std::optional<std::string> exception = exception_object(rest.substr(fields_size, exception_size));
    if (!kind_ok || !fields_ok || !message_ok || !exception)
    {
        return {};
    }
    return {true, fields, split, std::move(*exception), message};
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
    // Only the real token makes a payload ours. Families 0, 1 and 3 cannot produce it except by guessing 24 random
    // characters, so for them the message branch below must hold.
    FUZZ_CHECK(family == 2 || !v.ours);

    if (v.ours)
    {
        // The fragments are spliced in, because jspdlog trusts its own payloads, so the line is valid JSON only when
        // the fragments are. Only the splicing is checked: the exception goes under the error key at the split.
        std::string expected{HEADER};
        expected += v.fields.substr(0, v.split);
        if (!v.exception.empty())
        {
            expected += ",\"error\":";
            expected += v.exception;
        }
        expected += v.fields.substr(v.split);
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
