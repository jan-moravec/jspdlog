// Target 2: fields. A byte-coded sequence of operations runs on jspdlog::fields and on a reference model, then the
// result is compared as a set, as bound context and as a log line. The model is the specification of the semantics: a
// key that is not plain is rejected and leaves the set as it was, keys keep the position of their first insertion, a
// repeated key replaces the value, and a merge lets the right-hand side win. A line is the bound fields followed by the
// fields of the call, which the target keeps free of bound and repeated keys. Some values are exceptions, which have
// fixed member names. A braced list escapes a key that a fields object rejects. A last line is logged with an exception
// first, whose member names the options of the sink rename.
#include "fuzz_support.h"

#include <cmath>
#include <exception>
#include <set>
#include <stdexcept>

namespace
{

using fuzz::ojson;

// Keys the logger writes itself in this target. A fuzzed field key must not equal one (duplicate keys are the caller's
// problem), so a clash gets underscores appended.
const std::vector<std::string> RESERVED_KEYS = {"logger", "level", "message"};

// The names of the members of the exception of a call in the lines of this target.
constexpr const char *TYPE_KEY = "renamed_type_key";
constexpr const char *MESSAGE_KEY = "renamed_message_key";
constexpr const char *CAUSE_KEY = "renamed_cause_key";
// The error key of the exception call, longer than any fuzzed key, so that no field has it: that would write it twice,
// which is the caller's problem.
constexpr const char *ERROR_KEY = "renamed_error_key";

// The object that a std::runtime_error is written as, with these member names. what() ends the message at its first
// null character.
ojson exception_model(const std::string &message, const char *type_key = "type", const char *message_key = "message")
{
    ojson object = ojson::object();
    object[type_key] = "std::runtime_error";
    object[message_key] = fuzz::written_text(message.substr(0, message.find('\0')));
    return object;
}

// The letters that unused_key steps through: the four of the tiny alphabet, and enough after them that a braced list of
// distinct keys can be all letters when the bound keys take those four.
constexpr char LAST_LETTER = 'i';

bool is_letter_key(const std::string &k)
{
    return k.size() == 1 && k[0] >= 'a' && k[0] <= LAST_LETTER;
}

// The reference: an insertion-ordered list of key and JSON value.
struct model
{
    std::vector<std::pair<std::string, ojson>> items;

    // Stores under the key as it is written, so keys that are written alike are one.
    void put(const std::string &given, ojson value)
    {
        const std::string key = fuzz::written_text(given);
        for (auto &item : items)
        {
            if (item.first == key)
            {
                item.second = std::move(value);
                return;
            }
        }
        items.emplace_back(key, std::move(value));
    }

    void merge(const model &other)
    {
        for (const auto &item : other.items)
        {
            put(item.first, item.second);
        }
    }

    [[nodiscard]] ojson to_json() const
    {
        ojson object = ojson::object();
        for (const auto &item : items)
        {
            object[item.first] = item.second;
        }
        return object;
    }
};

struct built
{
    jspdlog::fields f;
    model m;
};

class builder
{
public:
    explicit builder(fuzz::reader &reader)
        : r_(reader)
    {
    }

    // Keys that top-level inserts must not use, compared as written: the bound keys, for fields passed per call.
    void exclude(std::set<std::string> keys) { excluded_ = std::move(keys); }

    // Reads up to max_ops operations. A merge or a nested value reads a smaller set recursively.
    built build(unsigned depth, unsigned max_ops)
    {
        built out;
        const unsigned count = static_cast<unsigned>(r_.byte()) % (max_ops + 1);
        for (unsigned i = 0; i < count; ++i)
        {
            apply_(out, depth);
        }
        return out;
    }

private:
    std::string key_(jspdlog::fields &f, bool top_level)
    {
        // Most keys come from a tiny alphabet so that inserts collide and exercise replacement.
        const std::uint8_t b = r_.byte();
        std::string k = b < 128U ? std::string(1, static_cast<char>('a' + (b % 4U))) : r_.string(8);
        if (!jspdlog::detail::is_plain_key(k))
        {
            // fields rejects such a key at once and stays as it was. The target goes on with the plain form.
            const std::string before = f.to_json();
            bool rejected = false;
            try
            {
                f.insert(k, 0);
            }
            catch (const std::invalid_argument &)
            {
                rejected = true;
            }
            FUZZ_CHECK(rejected);
            FUZZ_CHECK(f.to_json() == before);
            k = fuzz::plain_key(k);
        }
        if (top_level)
        {
            k = fuzz::avoid_reserved_key(std::move(k), RESERVED_KEYS);
            while (excluded_.count(fuzz::written_text(k)) != 0)
            {
                k += '~';
            }
        }
        return k;
    }

    void apply_(built &out, unsigned depth)
    {
        const unsigned op = static_cast<unsigned>(r_.byte()) % 7U;
        switch (op)
        {
        case 0:
        {
            const std::string k = key_(out.f, depth == 0);
            const std::string v = r_.string(16);
            static_cast<void>(r_.byte()); // unused, and read so that an input keeps its meaning
            out.f.insert(k, std::string_view{v});
            out.m.put(k, ojson(fuzz::written_text(v)));
            break;
        }
        case 1:
        {
            const std::string k = key_(out.f, depth == 0);
            const unsigned width = static_cast<unsigned>(r_.byte()) % 8U;
            const auto bits = r_.value<std::uint64_t>();
            switch (width)
            {
            case 0:
                out.f.insert(k, static_cast<std::int8_t>(bits));
                out.m.put(k, ojson(static_cast<std::int64_t>(static_cast<std::int8_t>(bits))));
                break;
            case 1:
                out.f.insert(k, static_cast<std::int16_t>(bits));
                out.m.put(k, ojson(static_cast<std::int64_t>(static_cast<std::int16_t>(bits))));
                break;
            case 2:
                out.f.insert(k, static_cast<std::int32_t>(bits));
                out.m.put(k, ojson(static_cast<std::int64_t>(static_cast<std::int32_t>(bits))));
                break;
            case 3:
                out.f.insert(k, static_cast<std::int64_t>(bits));
                out.m.put(k, ojson(static_cast<std::int64_t>(bits)));
                break;
            case 4:
                out.f.insert(k, static_cast<std::uint8_t>(bits));
                out.m.put(k, ojson(static_cast<std::uint64_t>(static_cast<std::uint8_t>(bits))));
                break;
            case 5:
                out.f.insert(k, static_cast<std::uint16_t>(bits));
                out.m.put(k, ojson(static_cast<std::uint64_t>(static_cast<std::uint16_t>(bits))));
                break;
            case 6:
                out.f.insert(k, static_cast<std::uint32_t>(bits));
                out.m.put(k, ojson(static_cast<std::uint64_t>(static_cast<std::uint32_t>(bits))));
                break;
            default:
                out.f.insert(k, bits);
                out.m.put(k, ojson(bits));
                break;
            }
            break;
        }
        case 2:
        {
            const std::string k = key_(out.f, depth == 0);
            const auto d = r_.value<double>();
            out.f.insert(k, d);
            out.m.put(k, std::isfinite(d) ? ojson(d) : ojson(nullptr));
            break;
        }
        case 3:
        {
            const std::string k = key_(out.f, depth == 0);
            switch (r_.byte() % 4U)
            {
            case 0:
                out.f.insert(k, true);
                out.m.put(k, ojson(true));
                break;
            case 1:
                out.f.insert(k, false);
                out.m.put(k, ojson(false));
                break;
            case 2:
                out.f.insert(k, nullptr);
                out.m.put(k, ojson(nullptr));
                break;
            default:
            {
                const char *none = nullptr;
                out.f.insert(k, none);
                out.m.put(k, ojson(nullptr));
                break;
            }
            }
            break;
        }
        case 4:
        {
            const std::string k = key_(out.f, depth == 0);
            const built nested = depth < MAX_DEPTH ? build(depth + 1, 4) : built{};
            out.f.insert(k, nested.f);
            out.m.put(k, nested.m.to_json());
            break;
        }
        case 5:
        {
            // An exception with a nested cause.
            const std::string k = key_(out.f, depth == 0);
            const std::string outer = r_.string(16);
            const std::string inner = r_.string(8);
            try
            {
                try
                {
                    throw std::runtime_error(inner);
                }
                catch (...)
                {
                    std::throw_with_nested(std::runtime_error(outer));
                }
            }
            catch (const std::runtime_error &ex)
            {
                out.f.insert(k, ex);
            }
            ojson object = exception_model(outer);
            object["cause"] = exception_model(inner);
            out.m.put(k, std::move(object));
            break;
        }
        default:
        {
            const built other = build(depth, 3);
            out.f.merge(other.f);
            out.m.merge(other.m);
            break;
        }
        }
    }

    static constexpr unsigned MAX_DEPTH = 4;
    fuzz::reader &r_;
    std::set<std::string> excluded_;
};

// The fields as serialized, parsed back, must equal the model, in the same order.
void check_set(const built &b)
{
    FUZZ_CHECK(b.f.size() == b.m.items.size());
    FUZZ_CHECK(b.f.empty() == b.m.items.empty());
    const ojson parsed = ojson::parse(b.f.to_json(), nullptr, false);
    FUZZ_CHECK(parsed.is_object());
    FUZZ_CHECK(parsed.dump() == b.m.to_json().dump());
    for (const auto &item : b.m.items)
    {
        FUZZ_CHECK(b.f.contains(item.first));
    }
}

// The number of keys a parser sees in the top-level object of a line, a key that appears twice counted twice.
std::size_t count_top_level_keys(const std::string &line)
{
    std::size_t keys = 0;
    const auto count = [&keys](int depth, ojson::parse_event_t event, const ojson & /*unused*/) {
        keys += depth == 1 && event == ojson::parse_event_t::key ? 1U : 0U;
        return true;
    };
    FUZZ_CHECK(!ojson::parse(line, count, false).is_discarded());
    return keys;
}

// A plain key of a braced list, which is not among the used ones and is added to them, so that it differs from the
// bound keys and from the other keys of the list. A letter that is used moves on to the next one. raw, when given,
// receives the text the key was made from.
std::string unused_key(fuzz::reader &r, std::set<std::string> &used, std::string *raw = nullptr)
{
    const std::uint8_t b = r.byte();
    std::string k = b < 128U ? std::string(1, static_cast<char>('a' + (b % 4U))) : r.string(8);
    if (raw != nullptr)
    {
        *raw = k;
    }
    k = fuzz::avoid_reserved_key(fuzz::plain_key(k), RESERVED_KEYS);
    while (!used.insert(k).second)
    {
        if (is_letter_key(k) && k[0] != LAST_LETTER)
        {
            ++k[0];
        }
        else
        {
            k += '~';
        }
    }
    return k;
}

// A value whose serializer writes part of an object and then throws.
struct throws_halfway
{
    const std::string *what;
};

void jspdlog_serialize(jspdlog::json_writer &w, const throws_halfway &t)
{
    w.begin_object();
    w.member("x", 1);
    w.key("y");
    w.begin_array();
    throw std::runtime_error(*t.what);
}

// The placeholder written for a value whose serializer threw: what() ends at its first null character, and at most 256
// bytes of it are kept, without the last UTF-8 sequence when the limit cuts it.
std::string placeholder(const std::string &what)
{
    std::string text = what.substr(0, what.find('\0'));
    if (text.size() > 256)
    {
        std::size_t end = 256;
        for (int i = 0; i < 3 && (static_cast<unsigned char>(text[end]) & 0xC0U) == 0x80U; ++i)
        {
            --end;
        }
        text.resize(end);
    }
    return "<jspdlog: serializer threw: " + text + ">";
}

// A braced list with values that throw gives the line of a fields object that holds their placeholders instead, whether
// the throwing value is lazy or a serializer that stopped half way.
void check_throwing_values(
    fuzz::reader &r,
    const jspdlog::json_logger &logger,
    const std::set<std::string> &bound_keys,
    std::vector<std::string> &lines
)
{
    std::set<std::string> used = bound_keys;
    const auto next_key = [&r, &used] { return unused_key(r, used); };
    const std::string k0 = next_key();
    const std::string k1 = next_key();
    const std::string k2 = next_key();
    // Repeated, so that what() can be longer than the limit.
    const std::string piece = r.string(16);
    const unsigned repeats = 1U + r.byte();
    std::string what;
    for (unsigned i = 0; i < repeats && what.size() < 600; ++i)
    {
        what += piece;
    }
    const auto lazy = [&what]() -> int { throw std::runtime_error(what); };
    const throws_halfway halfway{&what};

    jspdlog::fields object;
    object.insert(k0, placeholder(what));
    object.insert(k1, 1);
    object.insert(k2, placeholder(what));

    lines.clear();
    logger.info({k0, lazy, k1, 1, k2, halfway}, "m");
    logger.info(object, "m");
    FUZZ_CHECK(lines.size() == 2);
    FUZZ_CHECK(lines[0] == lines[1]);
    static_cast<void>(fuzz::parse_line(lines[0], "\n"));
}

// A key that is not plain: a fields object rejects it, and a braced list escapes it, so the line holds it as the text
// with invalid UTF-8 replaced.
void check_escaped_key(
    const std::string &raw,
    const jspdlog::json_logger &logger,
    const std::set<std::string> &bound_keys,
    std::vector<std::string> &lines
)
{
    if (jspdlog::detail::is_plain_key(raw))
    {
        return;
    }
    bool rejected = false;
    try
    {
        const jspdlog::fields f{raw, 1};
    }
    catch (const std::invalid_argument &)
    {
        rejected = true;
    }
    FUZZ_CHECK(rejected);
    const std::string written = fuzz::written_text(raw);
    if (bound_keys.count(written) != 0)
    {
        return; // the same key twice, which is the caller's problem
    }
    lines.clear();
    logger.info({raw, 1});
    FUZZ_CHECK(lines.size() == 1U);
    const ojson parsed = fuzz::parse_line(lines[0], "\n");
    FUZZ_CHECK(count_top_level_keys(lines[0]) == parsed.size());
    FUZZ_CHECK(parsed.size() == bound_keys.size() + 3U);
    FUZZ_CHECK(parsed.contains(written) && parsed[written] == 1);
}

// A braced list gives byte for byte the line that a fields object built from the same pairs gives. Its keys differ
// from the bound ones and from each other, so the line parses with every key once.
void check_braced_list(
    fuzz::reader &r,
    const jspdlog::json_logger &logger,
    const std::set<std::string> &bound_keys,
    std::vector<std::string> &lines
)
{
    std::set<std::string> used = bound_keys;
    const auto next_key = [&r, &used] { return unused_key(r, used); };
    std::string raw;
    const std::string k0 = unused_key(r, used, &raw);
    const std::string k1 = next_key();
    const std::string k2 = next_key();
    const std::string k3 = next_key();
    const auto number = r.value<std::int64_t>();
    const std::string text = r.string(12);
    const auto real = r.value<double>();
    const std::optional<std::int64_t> maybe = (r.byte() & 1U) != 0 ? std::optional<std::int64_t>{number} : std::nullopt;
    const bool with_message = (r.byte() & 1U) != 0;

    const std::string k4 = next_key();
    const std::runtime_error failure(text);

    jspdlog::fields object;
    object.insert(k0, number);
    object.insert(k1, text);
    object.insert(k2, real);
    object.insert(k3, maybe);
    object.insert(k4, failure);

    lines.clear();
    if (with_message)
    {
        logger.info({k0, number, k1, text, k2, real, k3, maybe, k4, failure}, "m {}", 1);
        logger.info(object, "m {}", 1);
    }
    else
    {
        logger.info({k0, number, k1, text, k2, real, k3, maybe, k4, failure});
        logger.info(object);
    }
    // The same list with lazy values, which run only when the line is written.
    const auto lazy_number = [number] { return number; };
    const auto lazy_text = [&text]() -> const std::string & { return text; };
    const auto lazy_failure = [&failure]() -> const std::runtime_error & { return failure; };
    if (with_message)
    {
        logger.info({k0, lazy_number, k1, lazy_text, k2, real, k3, maybe, k4, lazy_failure}, "m {}", 1);
    }
    else
    {
        logger.info({k0, lazy_number, k1, lazy_text, k2, real, k3, maybe, k4, lazy_failure});
    }
    FUZZ_CHECK(lines.size() == 3U);
    // A parser keeps one of two equal keys, so a duplicate shows as more keys in the text than in the object.
    FUZZ_CHECK(count_top_level_keys(lines[0]) == fuzz::parse_line(lines[0], "\n").size());
    FUZZ_CHECK(lines[0] == lines[1]);
    FUZZ_CHECK(lines[0] == lines[2]);
    check_escaped_key(raw, logger, bound_keys, lines);
}

// The line of an exception call: the bound fields, the fields of the call, then the exception.
ojson exception_line(const model &bound, const model &call, const ojson &exception)
{
    model merged = bound;
    merged.items.insert(merged.items.end(), call.items.begin(), call.items.end());
    merged.items.emplace_back(ERROR_KEY, exception);
    ojson object = ojson::object();
    object["logger"] = "t";
    object["level"] = "error";
    for (const auto &item : merged.items)
    {
        object[item.first] = item.second;
    }
    return object;
}

} // namespace

// NOLINTNEXTLINE(readability-identifier-naming): libFuzzer requires this name
extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t *data, std::size_t size)
{
    fuzz::reader r(fuzz::as_text(data, size));
    builder b(r);

    const built a = b.build(0, 12); // bound to a child logger
    const built c = b.build(0, 6);  // bound to a grandchild
    model bound = a.m;
    bound.merge(c.m);
    std::set<std::string> bound_keys;
    for (const auto &item : bound.items)
    {
        bound_keys.insert(item.first);
    }
    b.exclude(bound_keys);
    const built d = b.build(0, 6); // passed per call, with no bound key
    b.exclude({});
    const bool with_message = (r.byte() & 1U) != 0;
    const std::string message = r.string(24);

    // 1. Each set on its own, and the operators that combine sets.
    check_set(a);
    check_set(c);
    check_set(d);
    {
        built sum;
        sum.f = a.f + c.f;
        sum.m = a.m;
        sum.m.merge(c.m);
        check_set(sum);
    }

    // 2. Bound context: with() merges, and the original logger does not change.
    jspdlog::json_options options = fuzz::deterministic_options();
    options.exception.key = ERROR_KEY;
    options.exception.type = TYPE_KEY;
    options.exception.message = MESSAGE_KEY;
    options.exception.cause = CAUSE_KEY;
    options.on_duplicate_key = fuzz::fail_on_duplicate_key;
    const fuzz::harness h("t", options);
    const jspdlog::json_logger child = h.logger.with(a.f);
    const jspdlog::json_logger grandchild = child.with(c.f);
    FUZZ_CHECK(h.logger.context().empty());
    FUZZ_CHECK(child.context().size() == a.m.items.size());
    FUZZ_CHECK(grandchild.context().size() == bound.items.size());

    // 3. The line: header, then bound fields, then per-call fields, then the message. Keys are not merged; the
    // per-call set has no bound key, so the line has every key once.
    model line = bound;
    line.items.insert(line.items.end(), d.m.items.begin(), d.m.items.end());
    if (with_message)
    {
        grandchild.info(d.f, message);
    }
    else
    {
        grandchild.info(d.f);
    }
    FUZZ_CHECK(h.sink->lines.size() == 1);
    const std::string text = h.sink->lines.front();
    check_braced_list(r, grandchild, bound_keys, h.sink->lines);
    check_throwing_values(r, grandchild, bound_keys, h.sink->lines);
    ojson expected = ojson::object();
    expected["logger"] = "t";
    expected["level"] = "info";
    for (const auto &item : line.items)
    {
        expected[item.first] = item.second;
    }
    if (with_message)
    {
        expected["message"] = fuzz::written_text(message);
    }
    const ojson parsed = fuzz::parse_line(text, "\n");
    FUZZ_CHECK(parsed.dump() == expected.dump());

    // Per-call fields do not stick: the next call on the same logger writes only the bound ones.
    h.sink->lines.clear();
    grandchild.info("bound only");
    ojson bound_only = ojson::object();
    bound_only["logger"] = "t";
    bound_only["level"] = "info";
    for (const auto &item : bound.items)
    {
        bound_only[item.first] = item.second;
    }
    bound_only["message"] = "bound only";
    FUZZ_CHECK(fuzz::parse_line(h.sink->last(), "\n").dump() == bound_only.dump());

    // An exception call with the same fields, and a cause.
    const std::string inner = r.string(8);
    try
    {
        try
        {
            throw std::runtime_error(inner);
        }
        catch (...)
        {
            std::throw_with_nested(std::runtime_error(message));
        }
    }
    catch (const std::runtime_error &ex)
    {
        grandchild.error(ex, d.f, "failed");
    }
    ojson exception = exception_model(message, TYPE_KEY, MESSAGE_KEY);
    exception[CAUSE_KEY] = exception_model(inner, TYPE_KEY, MESSAGE_KEY);
    ojson failed = exception_line(bound, d.m, exception);
    failed["message"] = "failed";
    FUZZ_CHECK(fuzz::parse_line(h.sink->last(), "\n").dump() == failed.dump());
    return 0;
}
