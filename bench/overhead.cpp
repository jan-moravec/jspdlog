// Single-thread benchmark that splits the cost of a jspdlog call into stages and compares each with plain spdlog.
//
// - front: the call up to the sink, with a sink that does not format. For jspdlog this is the level check, the message
//   formatting, the escaping, the payload header and the copy of the payload into spdlog's buffer.
// - formatter: one formatter->format call on a stored log_msg, so only the formatter.
// - payload steps: the string handling of the payload, one step at a time, outside spdlog.
// - end to end: a sink that formats every line, as in jspdlog_bench.
//
// The numbers are for comparing cases within one run on one machine.
//
// Usage: jspdlog_overhead [iterations]. Prints a Markdown table on stdout.

#include <jspdlog/jspdlog.h>

#include <spdlog/details/null_mutex.h>
#include <spdlog/logger.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/base_sink.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace
{

// Counts bytes so the work cannot be optimized away. Every case adds to it.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): written by the sinks and the cases
std::size_t g_bytes = 0;

// Formats like a real sink and keeps only the byte count.
class discard_sink final : public spdlog::sinks::base_sink<spdlog::details::null_mutex>
{
protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        g_bytes += formatted.size();
    }
    void flush_() override {}
};

// Does not format: measures everything before the formatter.
class no_format_sink final : public spdlog::sinks::base_sink<spdlog::details::null_mutex>
{
protected:
    void sink_it_(const spdlog::details::log_msg &msg) override { g_bytes += msg.payload.size(); }
    void flush_() override {}
};

// Keeps the last message and a copy of the formatter that the logger installed.
class capture_sink final : public spdlog::sinks::base_sink<spdlog::details::null_mutex>
{
public:
    std::string payload;
    std::string name;
    spdlog::level::level_enum lvl = spdlog::level::info;
    std::unique_ptr<spdlog::formatter> fmt;

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        payload.assign(msg.payload.data(), msg.payload.size());
        name.assign(msg.logger_name.data(), msg.logger_name.size());
        lvl = msg.level;
        fmt = formatter_->clone();
    }
    void flush_() override {}
};

struct result
{
    std::string group;
    std::string name;
    double ns_per_call = 0.0;
};

constexpr int REPEATS = 7;

double measure(std::size_t iterations, const std::function<void()> &call)
{
    for (std::size_t i = 0; i < (iterations / 10) + 1; ++i)
    {
        call();
    }
    double best = std::numeric_limits<double>::max();
    for (int rep = 0; rep < REPEATS; ++rep)
    {
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < iterations; ++i)
        {
            call();
        }
        const auto elapsed = std::chrono::steady_clock::now() - start;
        best =
            std::min(best, std::chrono::duration<double, std::nano>(elapsed).count() / static_cast<double>(iterations));
    }
    return best;
}

// A spdlog pattern that writes the same header as jspdlog's defaults. The message is not escaped, so this is the
// cheapest JSON-shaped line spdlog alone can give, and it is only valid JSON for messages without quotes or controls.
constexpr const char *JSON_PATTERN =
    R"({"timestamp":"%Y-%m-%dT%H:%M:%S.%eZ","logger":"%n","level":"%l","process":%P,"message":"%v"})";

std::unique_ptr<spdlog::formatter> json_pattern()
{
    return std::make_unique<spdlog::pattern_formatter>(JSON_PATTERN, spdlog::pattern_time_type::utc);
}

} // namespace

// NOLINTNEXTLINE(misc-const-correctness): main takes char **
int main(int argc, char **argv)
{
    std::size_t iterations = 500000;
    if (argc > 1)
    {
        iterations = static_cast<std::size_t>(std::strtoull(argv[1], nullptr, 10));
        if (iterations == 0)
        {
            std::fprintf(stderr, "usage: %s [iterations]\n", argv[0]);
            return 2;
        }
    }

    std::vector<result> results;
    std::string group;
    const auto run = [&](const std::string &name, const std::function<void()> &call) {
        results.push_back({group, name, measure(iterations, call)});
    };

    const std::string user = "alice";

    group = "front (no formatting in the sink)";
    {
        spdlog::logger logger("bench", std::make_shared<no_format_sink>());
        run("spdlog, message", [&] { logger.info("request {} handled in {} ms", 42, 7); });
        run("spdlog, message with 2 values inline",
            [&] { logger.info("user={} status={} request {} handled in {} ms", user, 200, 42, 7); });
    }
    {
        const jspdlog::json_logger logger("bench", std::make_shared<no_format_sink>());
        run("jspdlog, message", [&] { logger.info("request {} handled in {} ms", 42, 7); });
        run("jspdlog, 2 fields + message",
            [&] { logger.info({"user", user, "status", 200}, "request {} handled in {} ms", 42, 7); });
    }

    group = "formatter only (one format call on a stored message)";
    {
        // A plain spdlog message, as spdlog would store it.
        const std::string text = "request 42 handled in 7 ms";
        const spdlog::details::log_msg plain(spdlog::source_loc{}, "bench", spdlog::level::info, text);
        spdlog::memory_buf_t out;
        const auto default_once = std::make_unique<spdlog::pattern_formatter>();
        run("spdlog default pattern", [&] {
            out.clear();
            default_once->format(plain, out);
            g_bytes += out.size();
        });
        const auto pattern = json_pattern();
        run("spdlog JSON-shaped pattern, message not escaped", [&] {
            out.clear();
            pattern->format(plain, out);
            g_bytes += out.size();
        });
        jspdlog::json_formatter jf;
        run("json_formatter, foreign message (escaped whole)", [&] {
            out.clear();
            jf.format(plain, out);
            g_bytes += out.size();
        });

        // Payloads as a json_logger writes them.
        const auto cap = std::make_shared<capture_sink>();
        const jspdlog::json_logger logger("bench", cap);
        logger.info("request {} handled in {} ms", 42, 7);
        const std::string payload_msg = cap->payload;
        logger.info({"user", user, "status", 200}, "request {} handled in {} ms", 42, 7);
        const std::string payload_fields = cap->payload;
        const auto fmt = std::move(cap->fmt);
        const spdlog::details::log_msg msg_only(spdlog::source_loc{}, "bench", spdlog::level::info, payload_msg);
        const spdlog::details::log_msg with_fields(spdlog::source_loc{}, "bench", spdlog::level::info, payload_fields);
        run("json_formatter, payload: message", [&] {
            out.clear();
            fmt->format(msg_only, out);
            g_bytes += out.size();
        });
        run("json_formatter, payload: 2 fields + message", [&] {
            out.clear();
            fmt->format(with_fields, out);
            g_bytes += out.size();
        });
        const auto &token = jspdlog::detail::process_token();
        run("parse_payload alone (2 fields + message)", [&] {
            const auto parsed = jspdlog::detail::parse_payload(payload_fields, token);
            g_bytes += parsed.message.size();
        });
        std::fprintf(
            stderr,
            "payload sizes: message %zu B, 2 fields + message %zu B\n",
            payload_msg.size(),
            payload_fields.size()
        );
    }

    group = "payload steps (string handling only, outside spdlog)";
    {
        const auto &token = jspdlog::detail::process_token();
        spdlog::memory_buf_t msg;
        spdlog::memory_buf_t escaped;
        spdlog::memory_buf_t spdlog_buf;
        const auto format_msg = [&] {
            msg.clear();
            spdlog::fmt_lib::format_to(std::back_inserter(msg), "request {} handled in {} ms", 42, 7);
        };
        run("1. format the message", [&] {
            format_msg();
            g_bytes += msg.size();
        });
        run("2. + escape it into a second buffer", [&] {
            format_msg();
            escaped.clear();
            jspdlog::detail::append_json_quoted(escaped, std::string_view{msg.data(), msg.size()});
            g_bytes += escaped.size();
        });
        run("3. + payload header around it", [&] {
            format_msg();
            escaped.clear();
            jspdlog::detail::write_payload(
                escaped, token, [](spdlog::memory_buf_t &) {}, [](spdlog::memory_buf_t &) {}
            );
            jspdlog::detail::append_json_quoted(escaped, std::string_view{msg.data(), msg.size()});
            g_bytes += escaped.size();
        });
        run("4. + copy into spdlog's buffer through \"{}\"", [&] {
            format_msg();
            escaped.clear();
            jspdlog::detail::write_payload(
                escaped, token, [](spdlog::memory_buf_t &) {}, [](spdlog::memory_buf_t &) {}
            );
            jspdlog::detail::append_json_quoted(escaped, std::string_view{msg.data(), msg.size()});
            spdlog_buf.clear();
            spdlog::fmt_lib::format_to(
                std::back_inserter(spdlog_buf), "{}", spdlog::fmt_lib::string_view{escaped.data(), escaped.size()}
            );
            g_bytes += spdlog_buf.size();
        });
    }

    group = "end to end (the sink formats every line)";
    {
        spdlog::logger logger("bench", std::make_shared<discard_sink>());
        run("spdlog default pattern, message", [&] { logger.info("request {} handled in {} ms", 42, 7); });
    }
    {
        const auto sink = std::make_shared<discard_sink>();
        sink->set_formatter(json_pattern());
        spdlog::logger logger("bench", sink);
        run("spdlog JSON-shaped pattern, message", [&] { logger.info("request {} handled in {} ms", 42, 7); });
        run("spdlog JSON-shaped pattern, 2 values inline",
            [&] { logger.info(R"(request {} handled in {} ms","user":"{}","status":{})", 42, 7, user, 200); });
    }
    {
        const jspdlog::json_logger logger("bench", std::make_shared<discard_sink>());
        run("jspdlog, message", [&] { logger.info("request {} handled in {} ms", 42, 7); });
        run("jspdlog, 2 fields + message",
            [&] { logger.info({"user", user, "status", 200}, "request {} handled in {} ms", 42, 7); });
    }

    std::printf("| Stage | Case | ns per call |\n");
    std::printf("| ----- | ---- | ----------: |\n");
    for (const auto &r : results)
    {
        std::printf("| %s | %s | %.1f |\n", r.group.c_str(), r.name.c_str(), r.ns_per_call);
    }
    std::printf("\n%zu iterations per repeat, best of %d, one thread.\n", iterations, REPEATS);
    return g_bytes == 0 ? 1 : 0;
}
