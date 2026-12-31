// Target 3: logger_line. Fuzzes everything a user configures: the logger name, every header key, the message key, the
// time type, the line terminator and the message, on top of the defaults or of one of the schema presets, which add
// their level names, timestamp style and flat call site. With the top bit of the preset byte set, static fields are
// fuzzed too, which every line must have. With bit 0x40 of the preset byte set, the lines have a size limit, and a line
// that is cut must say so and keep to it. The option keys are made plain, as the options require, and one with a quote
// must be rejected. Percent signs in keys and names, and quotes and control bytes in names, must never change the shape
// of the line. The message is also read as a traceparent header: one that parses must be written back by trace_fields
// with the same hex. The logger name is too short to hold one. With the top flag bit set, a time anywhere in the range
// of the clock is formatted too, and its timestamp compared with the model.
#include <jspdlog/presets.h>
#include <jspdlog/trace.h>

#include "fuzz_support.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <set>
#include <stdexcept>
#include <system_error>

namespace
{

using fuzz::ojson;

struct header_key
{
    bool enabled = false;
    std::string key;
};

// A static field as configured: its key, the text of its value, and whether the value is an exception with that text.
struct static_field
{
    std::string key;
    std::string value;
    bool exception = false;
};

// The object or string that the line holds for the value of a static field. An exception has the fixed member names.
ojson static_value(const static_field &field)
{
    if (!field.exception)
    {
        return fuzz::written_text(field.value);
    }
    ojson object = ojson::object();
    object["type"] = "std::runtime_error";
    // what() ends the message at its first null character.
    object["message"] = fuzz::written_text(field.value.substr(0, field.value.find('\0')));
    return object;
}

// Every static field is in the line, with its value.
void check_static_fields(const ojson &line, const std::vector<static_field> &sink_fields)
{
    for (const static_field &field : sink_fields)
    {
        FUZZ_CHECK(line.at(fuzz::written_text(field.key)) == static_value(field));
    }
}

// The terminators worth testing: none, LF and CR LF.
std::string_view eol_for(std::uint8_t choice)
{
    if (choice == 0)
    {
        return "";
    }
    return choice == 1 ? "\n" : "\r\n";
}

// A text that parses as a traceparent is one: a version of two lowercase hex digits other than ff, then the parts of
// version 00. Version 00 ends there; a later version may go on after a dash. trace_fields gives the parts back
// unchanged.
void check_traceparent(std::string_view text)
{
    const std::optional<jspdlog::trace_context> ctx = jspdlog::parse_traceparent(text);
    if (!ctx)
    {
        return;
    }
    FUZZ_CHECK(ctx->valid());
    const auto lower_hex = [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); };
    FUZZ_CHECK(text.size() >= 55 && text[2] == '-' && text[35] == '-' && text[52] == '-');
    FUZZ_CHECK(lower_hex(text[0]) && lower_hex(text[1]) && text.substr(0, 2) != "ff");
    FUZZ_CHECK(text.size() == 55 || (text.substr(0, 2) != "00" && text[55] == '-'));
    const std::string expected = R"({"trace_id":")" + std::string{text.substr(3, 32)} + R"(","span_id":")" +
                                 std::string{text.substr(36, 16)} + R"(","trace_flags":")" +
                                 std::string{text.substr(53, 2)} + R"("})";
    FUZZ_CHECK(jspdlog::trace_fields(*ctx).to_json() == expected);
}

// Whether the line was cut. A line that was not is within the limit, if there is one. A cut line gives a size larger
// than the limit, and is within it unless it holds nothing but the header keys, the static fields and that size.
bool check_limit(
    const ojson &parsed,
    std::string_view line,
    std::string_view eol,
    const jspdlog::json_options &options,
    const std::set<std::string> &header_keys
)
{
    if (!options.max_line_size)
    {
        return false;
    }
    const std::size_t size = fuzz::strip_eol(line, eol).size();
    if (!parsed.contains(options.truncated_key))
    {
        FUZZ_CHECK(size <= *options.max_line_size);
        return false;
    }
    const ojson &original = parsed.at(options.truncated_key);
    FUZZ_CHECK(original.is_number_unsigned() && original.get<std::size_t>() > *options.max_line_size);
    if (size > *options.max_line_size)
    {
        for (const std::string &key : fuzz::keys_of(parsed))
        {
            FUZZ_CHECK(key == options.truncated_key || header_keys.count(key) != 0);
        }
    }
    return true;
}

// A message logged with a time of the caller's choosing, as spdlog allows, has a valid timestamp: epoch milliseconds,
// or the RFC 3339 string of the model, or null for a year that RFC 3339 cannot write.
void check_time(
    const jspdlog::json_options &options,
    const std::set<std::string> &header_keys,
    std::string_view timestamp_key,
    std::string_view eol,
    std::int64_t wanted
)
{
    using clock = spdlog::log_clock;
    // Both ends are rounded toward zero, so every second between them converts to the clock without overflow.
    const std::int64_t lowest = std::chrono::duration_cast<std::chrono::seconds>(clock::duration::min()).count();
    const std::int64_t highest = std::chrono::duration_cast<std::chrono::seconds>(clock::duration::max()).count();
    const std::int64_t seconds = std::clamp(wanted, lowest, highest);

    jspdlog::json_formatter formatter(options);
    spdlog::details::log_msg msg("name", jspdlog::level::info, "x");
    msg.time = clock::time_point{std::chrono::duration_cast<clock::duration>(std::chrono::seconds(seconds))};
    spdlog::memory_buf_t buf;
    formatter.format(msg, buf);
    const std::string_view line{buf.data(), buf.size()};
    const ojson parsed = fuzz::parse_line(line, eol);
    check_limit(parsed, line, eol, options, header_keys);
    const ojson &ts = parsed.at(fuzz::written_text(timestamp_key));

    if (options.timestamp.format == jspdlog::timestamp_format::epoch_millis)
    {
        FUZZ_CHECK(ts == ojson(seconds * 1000));
        return;
    }
    const std::optional<std::string> utc = fuzz::rfc3339_utc_ms(seconds * 1000);
    if (options.timestamp.time_type == spdlog::pattern_time_type::utc)
    {
        if (!utc)
        {
            FUZZ_CHECK(ts.is_null());
            return;
        }
        const std::string text = ts.get<std::string>();
        // The model has milliseconds; the date and time before the fraction are the same in every style.
        FUZZ_CHECK(text.substr(0, 20) == utc->substr(0, 20));
        FUZZ_CHECK(text.find_first_not_of('0', 20) == text.size() - 1 && text.back() == 'Z');
        return;
    }
    // Local time can cross the first or the last year by the zone offset, so only its form is checked.
    if (ts.is_null())
    {
        return;
    }
    const std::string text = ts.get<std::string>();
    FUZZ_CHECK(text.size() >= 24 && text[4] == '-' && text[7] == '-' && text[10] == 'T' && text[13] == ':');
    FUZZ_CHECK(text.find_first_not_of("0123456789-+:.TZ") == std::string::npos);
}

// The options to start from: the defaults, or one of the presets.
jspdlog::json_options base_options(std::uint8_t choice)
{
    switch (choice % 5U)
    {
    case 1:
        return jspdlog::presets::ecs();
    case 2:
        return jspdlog::presets::gcp();
    case 3:
        return jspdlog::presets::datadog();
    case 4:
        return jspdlog::presets::otel();
    default:
        return {};
    }
}

// Logs an exception with a nested cause and checks that its members are named as the options say.
void check_exception(
    const fuzz::harness &h,
    const jspdlog::json_options &options,
    const std::vector<static_field> &sink_fields,
    const std::set<std::string> &header_keys,
    std::string_view eol
)
{
    h.sink->lines.clear();
    try
    {
        try
        {
            throw std::runtime_error("inner");
        }
        catch (...)
        {
            std::throw_with_nested(std::runtime_error("outer"));
        }
    }
    catch (const std::runtime_error &ex)
    {
        h.logger.error(ex);
    }
    FUZZ_CHECK(h.sink->lines.size() == 1);
    const ojson parsed = fuzz::parse_line(h.sink->lines.front(), eol);
    check_static_fields(parsed, sink_fields);
    // A cut line has the whole exception or none of it.
    if (check_limit(parsed, h.sink->lines.front(), eol, options, header_keys) &&
        !parsed.contains(fuzz::written_text(options.exception.key)))
    {
        return;
    }
    const ojson &error = parsed.at(fuzz::written_text(options.exception.key));
    const std::string type = fuzz::written_text(options.exception.type);
    const std::string message = fuzz::written_text(options.exception.message);
    const std::string cause = fuzz::written_text(options.exception.cause);
    FUZZ_CHECK((fuzz::keys_of(error) == std::vector<std::string>{type, message, cause}));
    FUZZ_CHECK(error.at(message) == ojson("outer"));
    FUZZ_CHECK((fuzz::keys_of(error.at(cause)) == std::vector<std::string>{type, message}));
    FUZZ_CHECK(error.at(cause).at(message) == ojson("inner"));
}

// A category whose name is fuzzed. The name ends at its first null byte, as a C string does.
class fuzzed_category final : public std::error_category
{
public:
    explicit fuzzed_category(std::string name)
        : name_(std::move(name))
    {
    }
    [[nodiscard]] const char *name() const noexcept override { return name_.c_str(); }
    [[nodiscard]] std::string message(int code) const override { return "m" + std::to_string(code); }

private:
    std::string name_;
};

// Logs a std::error_code and a std::system_error with a fuzzed code and category, and checks their members.
void check_error_code(
    const fuzz::harness &h,
    const jspdlog::json_options &options,
    const std::vector<static_field> &sink_fields,
    const std::set<std::string> &header_keys,
    std::string_view eol,
    int code,
    const std::string &category_name
)
{
    const fuzzed_category category(category_name);
    const std::error_code ec(code, category);
    for (const bool system : {false, true})
    {
        h.sink->lines.clear();
        if (system)
        {
            h.logger.error(std::system_error(ec, "context"));
        }
        else
        {
            h.logger.error(ec);
        }
        FUZZ_CHECK(h.sink->lines.size() == 1);
        const ojson parsed = fuzz::parse_line(h.sink->lines.front(), eol);
        check_static_fields(parsed, sink_fields);
        // A cut line has the whole exception or none of it.
        if (check_limit(parsed, h.sink->lines.front(), eol, options, header_keys) &&
            !parsed.contains(fuzz::written_text(options.exception.key)))
        {
            continue;
        }
        const ojson &error = parsed.at(fuzz::written_text(options.exception.key));
        const std::string type = fuzz::written_text(options.exception.type);
        const std::string message = fuzz::written_text(options.exception.message);
        const std::string code_key = fuzz::written_text(options.exception.code);
        const std::string category_key = fuzz::written_text(options.exception.category);
        FUZZ_CHECK((fuzz::keys_of(error) == std::vector<std::string>{type, message, code_key, category_key}));
        FUZZ_CHECK(error.at(type) == ojson(system ? "std::system_error" : "std::error_code"));
        FUZZ_CHECK(error.at(code_key) == ojson(code));
        FUZZ_CHECK(error.at(category_key) == ojson(fuzz::written_text(category.name())));
        if (!system)
        {
            FUZZ_CHECK(error.at(message) == ojson("m" + std::to_string(code)));
        }
    }
}

} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): libFuzzer requires this name
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    fuzz::reader r(fuzz::as_text(data, size));

    const std::uint8_t flags = r.byte();
    const std::uint8_t preset = r.byte();
    jspdlog::json_options options = base_options(preset);
    options.on_duplicate_key = fuzz::fail_on_duplicate_key;
    const auto eol_choice = static_cast<std::uint8_t>(r.byte() % 3U);
    const std::string name = r.string(16);

    // The formatter rejects a key that escaping would change and two equal keys. So make the keys of the line plain and
    // distinct.
    std::set<std::string> used{options.exception.key};
    const bool limited = (preset & 0x40U) != 0;
    if (limited)
    {
        used.insert(options.truncated_key);
    }
    if (options.source.flat)
    {
        used.insert(options.source.file);
        used.insert(options.source.line);
        used.insert(options.source.function);
    }
    const auto next_key = [&](bool enabled) {
        std::string key = fuzz::plain_key(r.string(8));
        if (enabled)
        {
            while (!used.insert(fuzz::written_text(key)).second)
            {
                key += '~';
            }
        }
        return header_key{enabled, std::move(key)};
    };
    const header_key timestamp = next_key((flags & 0x01U) != 0);
    const header_key logger = next_key((flags & 0x02U) != 0);
    const header_key level = next_key((flags & 0x04U) != 0);
    const header_key process = next_key((flags & 0x08U) != 0);
    const header_key thread = next_key((flags & 0x10U) != 0);
    const header_key source = next_key((flags & 0x20U) != 0);
    const header_key message_key = next_key(true);
    options.exception.cause = fuzz::plain_key(r.string(8));
    // Read only when asked for, so the other inputs keep their meaning.
    std::vector<static_field> sink_fields;
    if (preset >= 128U)
    {
        const unsigned count = 1U + (r.byte() % 3U);
        for (unsigned i = 0; i < count; ++i)
        {
            static_field field;
            field.key = next_key(true).key;
            field.value = r.string(8);
            field.exception = (r.byte() & 1U) != 0;
            if (field.exception)
            {
                options.static_fields.insert(field.key, std::runtime_error(field.value));
            }
            else
            {
                options.static_fields.insert(field.key, field.value);
            }
            sink_fields.push_back(std::move(field));
        }
    }
    if (limited)
    {
        options.max_line_size = 32U + (r.byte() * 4U);
    }
    const bool utc = (flags & 0x40U) != 0;
    const std::string_view eol = eol_for(eol_choice);
    const bool timed = (flags & 0x80U) != 0;
    const std::int64_t seconds = timed ? r.value<std::int64_t>() : 0;
    const std::string message{r.rest()};
    check_traceparent(message);

    const auto optional_key = [](const header_key &k) {
        return k.enabled ? std::optional<std::string>{k.key} : std::nullopt;
    };
    options.timestamp.key = optional_key(timestamp);
    options.logger_key = optional_key(logger);
    options.level_key = optional_key(level);
    options.process_key = optional_key(process);
    options.thread_key = optional_key(thread);
    const std::optional<std::string> site_key = optional_key(source);
    options.source.enabled = site_key.has_value();
    if (site_key)
    {
        options.source.key = *site_key;
    }
    options.message_key = message_key.key;
    options.timestamp.time_type = utc ? spdlog::pattern_time_type::utc : spdlog::pattern_time_type::local;
    options.eol = std::string{eol};
    options.severity_key.reset(); // a preset's severity field is not one of the fuzzed keys
    // The keys that are not made distinct above, such as those of an exception, can still be rejected.
    try
    {
        jspdlog::detail::validate(options);
    }
    catch (const std::invalid_argument &)
    {
        return 0;
    }
    // The keys of the header, in the documented order, and then those of the static fields.
    std::vector<std::string> expected_keys;
    for (const header_key *k : {&timestamp, &logger, &level, &process, &thread, &source})
    {
        if (!k->enabled)
        {
            continue;
        }
        if (k == &source && options.source.flat)
        {
            expected_keys.push_back(options.source.file);
            expected_keys.push_back(options.source.line);
            expected_keys.push_back(options.source.function);
            continue;
        }
        expected_keys.push_back(fuzz::written_text(k->key));
    }
    for (const static_field &field : sink_fields)
    {
        expected_keys.push_back(fuzz::written_text(field.key));
    }
    const std::set<std::string> header_keys(expected_keys.begin(), expected_keys.end());
    if (timed && timestamp.enabled)
    {
        check_time(options, header_keys, timestamp.key, eol, seconds);
    }

    const fuzz::harness h(name, options);
    h.logger.info(message);

    FUZZ_CHECK(h.sink->lines.size() == 1);
    const std::string &line = h.sink->lines.front();

    const ojson parsed = fuzz::parse_line(line, eol);

    // Every enabled key is present, in the documented order, and nothing else is. A cut line has the size it would have
    // had after the static fields, and its message only if some of it fits.
    const bool cut = check_limit(parsed, line, eol, options, header_keys);
    const bool has_message = !cut || parsed.contains(fuzz::written_text(message_key.key));
    if (cut)
    {
        expected_keys.push_back(options.truncated_key);
    }
    if (has_message)
    {
        expected_keys.push_back(fuzz::written_text(message_key.key));
    }
    FUZZ_CHECK(fuzz::keys_of(parsed) == expected_keys);
    check_static_fields(parsed, sink_fields);

    if (timestamp.enabled)
    {
        const auto &ts = parsed.at(fuzz::written_text(timestamp.key));
        if (options.timestamp.format == jspdlog::timestamp_format::epoch_millis)
        {
            FUZZ_CHECK(ts.is_number_integer());
        }
        else
        {
            FUZZ_CHECK(ts.is_string());
            const std::string text = ts.get<std::string>();
            FUZZ_CHECK(text.size() >= 20 && text[4] == '-' && text[7] == '-' && text[10] == 'T' && text[13] == ':');
            if (utc)
            {
                FUZZ_CHECK(text.back() == 'Z');
            }
        }
    }
    if (logger.enabled)
    {
        FUZZ_CHECK(parsed.at(fuzz::written_text(logger.key)) == ojson(fuzz::written_text(name)));
    }
    if (level.enabled)
    {
        const std::string info_name = options.level_names ? (*options.level_names)[2] : std::string{"info"};
        FUZZ_CHECK(parsed.at(fuzz::written_text(level.key)) == ojson(info_name));
    }
    if (process.enabled)
    {
        FUZZ_CHECK(parsed.at(fuzz::written_text(process.key)).is_number_integer());
    }
    if (thread.enabled)
    {
        FUZZ_CHECK(parsed.at(fuzz::written_text(thread.key)).is_number_integer());
    }
    if (source.enabled)
    {
        // The members of the call site, in an object under the source key or as fields of the line.
        const ojson &src = options.source.flat ? parsed : parsed.at(fuzz::written_text(source.key));
        FUZZ_CHECK(src.is_object());
        if (!options.source.flat)
        {
            FUZZ_CHECK((fuzz::keys_of(src) == std::vector<std::string>{"file", "line", "function"}));
        }
        const std::string file_key = options.source.flat ? options.source.file : "file";
        const std::string line_key = options.source.flat ? options.source.line : "line";
        FUZZ_CHECK(src.at(file_key).get<std::string>().find_first_of("/\\") == std::string::npos);
        FUZZ_CHECK(src.at(line_key).is_number_integer());
    }
    if (has_message)
    {
        // A cut message is the start of the whole one.
        const std::string whole = fuzz::written_text(message);
        const std::string written = parsed.at(fuzz::written_text(message_key.key)).get<std::string>();
        FUZZ_CHECK(cut ? whole.compare(0, written.size(), written) == 0 : written == whole);
    }
    // A line of a logger that jspdlog does not wrap has them too.
    h.sink->lines.clear();
    h.logger.spdlog_logger()->info("plain");
    FUZZ_CHECK(h.sink->lines.size() == 1);
    const ojson plain = fuzz::parse_line(h.sink->lines.front(), eol);
    check_static_fields(plain, sink_fields);
    check_limit(plain, h.sink->lines.front(), eol, options, header_keys);
    check_exception(h, options, sink_fields, header_keys, eol);
    // The code comes from the first bytes of the message, and the category from the logger name.
    int code = 0;
    std::memcpy(&code, message.data(), std::min(message.size(), sizeof code));
    check_error_code(h, options, sink_fields, header_keys, eol, code, name);
    // A key with a quote is rejected.
    {
        jspdlog::json_options bad = fuzz::deterministic_options();
        bad.message_key = message_key.key + "\"";
        bool threw = false;
        try
        {
            jspdlog::detail::validate(bad);
        }
        catch (const std::invalid_argument &)
        {
            threw = true;
        }
        FUZZ_CHECK(threw);
    }
    return 0;
}
