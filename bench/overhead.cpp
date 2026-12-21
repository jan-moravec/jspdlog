// Single-thread benchmark that splits the cost of a jspdlog call into stages and compares each with plain spdlog.
//
// - front: the call up to the sink, with a sink that does not format. For jspdlog this is the level check, the message
//   formatting, the escaping and the payload header.
// - formatter: one formatter->format call on a stored log_msg, so only the formatter.
// - payload steps: the string handling of the payload, one step at a time, outside spdlog.
// - end to end: a sink that formats every line, as in jspdlog_bench.
// - file: the same calls through spdlog's basic_file_sink_mt into a file in the temporary directory, which is removed
//   afterwards. These cases run a tenth of the iterations, to keep the file small.
//
// A jspdlog line holds the process and thread ids by default, and spdlog's default pattern has neither. So the last two
// groups have cases with the ids and without them for both libraries. The last column is the size of the line, or of
// the part that a case produces.
//
// The numbers are for comparing cases with the same message within one run on one machine.
//
// Usage: jspdlog_overhead [iterations]. Prints a Markdown table on stdout.

#include <jspdlog/factories.h>
#include <jspdlog/jspdlog.h>

#include <spdlog/details/null_mutex.h>
#include <spdlog/logger.h>
#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/base_sink.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace
{

// Counts bytes so the work cannot be optimized away. Every case adds to it, except those that write to a file.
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
    std::unique_ptr<spdlog::formatter> fmt;

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        payload.assign(msg.payload.data(), msg.payload.size());
        name.assign(msg.logger_name.data(), msg.logger_name.size());
        fmt = formatter_->clone();
    }
    void flush_() override {}
};

struct result
{
    std::string group;
    std::string name;
    double ns_per_call = 0.0;
    std::size_t bytes_per_call = 0;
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

// A spdlog pattern that writes the same line as jspdlog's defaults, which main checks. The message is not escaped, so
// the line is only valid JSON for messages without quotes, backslashes and control characters.
constexpr const char *JSON_PATTERN =
    R"({"timestamp":"%Y-%m-%dT%H:%M:%S.%e%z","logger":"%n","level":"%l","process":%P,"thread":%t,"message":"%v"})";

// spdlog's default pattern plus the process and thread ids, so it holds what a jspdlog line holds.
constexpr const char *TEXT_PATTERN_WITH_IDS = "[%Y-%m-%d %H:%M:%S.%e] [%n] [%l] [%P] [%t] %v";

std::unique_ptr<spdlog::formatter> pattern(const char *text)
{
    return std::make_unique<spdlog::pattern_formatter>(text, spdlog::pattern_time_type::local, "\n");
}

std::string line_of(spdlog::formatter &formatter, const spdlog::details::log_msg &msg)
{
    spdlog::memory_buf_t out;
    formatter.format(msg, out);
    return {out.data(), out.size()};
}

// Options for a line that holds what spdlog's default pattern holds, which is the time, logger, level and message.
jspdlog::json_options options_without_ids()
{
    jspdlog::json_options options;
    options.process_key = std::nullopt;
    options.thread_key = std::nullopt;
    return options;
}

// The messages of the cases that compare whole lines. None of them has a character to escape, except the quoted one.
constexpr auto LOG_SHORT = [](auto &logger) { logger.info("request {} handled in {} ms", 42, 7); };
constexpr auto LOG_SENTENCE = [](auto &logger) {
    logger.info(
        "lost the connection to {}, trying again in {} seconds (attempt {} of {})", "db1.example.com", 5, 2, 10
    );
};
constexpr auto LOG_QUOTED = [](auto &logger) {
    logger.info(
        "lost the connection to \"{}\", trying again in {} seconds (attempt {} of {})", "db1.example.com", 5, 2, 10
    );
};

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
    std::size_t rounds = iterations;
    const auto run = [&](const std::string &name, const std::function<void()> &call) {
        const double ns = measure(rounds, call);
        const std::size_t before = g_bytes;
        call();
        results.push_back({group, name, ns, g_bytes - before});
    };

    const std::string user = "alice";

    group = "front (no formatting in the sink)";
    {
        spdlog::logger logger("bench", std::make_shared<no_format_sink>());
        run("spdlog, message", [&] { LOG_SHORT(logger); });
        run("spdlog, message with 2 values inline",
            [&] { logger.info("user={} status={} request {} handled in {} ms", user, 200, 42, 7); });
        run("spdlog, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const jspdlog::json_logger logger("bench", std::make_shared<no_format_sink>());
        run("jspdlog, message", [&] { LOG_SHORT(logger); });
        run("jspdlog, 2 fields + message",
            [&] { logger.info({"user", user, "status", 200}, "request {} handled in {} ms", 42, 7); });
        run("jspdlog, sentence", [&] { LOG_SENTENCE(logger); });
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
        const auto json_shaped = pattern(JSON_PATTERN);
        jspdlog::json_formatter jf;
        const std::string expected = line_of(jf, plain);
        const std::string written = line_of(*json_shaped, plain);
        if (written != expected)
        {
            std::fprintf(
                stderr, "JSON_PATTERN must write the line of jspdlog:\n%s%s", expected.c_str(), written.c_str()
            );
            return 1;
        }
        run("spdlog JSON-shaped pattern, message not escaped", [&] {
            out.clear();
            json_shaped->format(plain, out);
            g_bytes += out.size();
        });
        run("json_formatter, foreign message (escaped whole)", [&] {
            out.clear();
            jf.format(plain, out);
            g_bytes += out.size();
        });

        // Payloads as a json_logger writes them.
        const auto cap = std::make_shared<capture_sink>();
        const jspdlog::json_logger logger("bench", cap);
        LOG_SHORT(logger);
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
    }

    group = "end to end (the sink formats every line)";
    {
        spdlog::logger logger("bench", std::make_shared<discard_sink>());
        run("spdlog default pattern, message", [&] { LOG_SHORT(logger); });
        run("spdlog default pattern, sentence", [&] { LOG_SENTENCE(logger); });
        run("spdlog default pattern, sentence with a quoted name", [&] { LOG_QUOTED(logger); });
    }
    {
        const auto sink = std::make_shared<discard_sink>();
        sink->set_formatter(pattern(TEXT_PATTERN_WITH_IDS));
        spdlog::logger logger("bench", sink);
        run("spdlog text pattern with ids, message", [&] { LOG_SHORT(logger); });
        run("spdlog text pattern with ids, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const auto sink = std::make_shared<discard_sink>();
        sink->set_formatter(pattern(JSON_PATTERN));
        spdlog::logger logger("bench", sink);
        run("spdlog JSON-shaped pattern, message", [&] { LOG_SHORT(logger); });
        run("spdlog JSON-shaped pattern, sentence", [&] { LOG_SENTENCE(logger); });
        // The pattern closes the string of the last value, so that value is the name.
        run("spdlog JSON-shaped pattern, 2 values inline",
            [&] { logger.info(R"(request {} handled in {} ms","status":{},"user":"{})", 42, 7, 200, user); });
    }
    {
        const jspdlog::json_logger logger("bench", std::make_shared<discard_sink>(), options_without_ids());
        run("jspdlog without ids, message", [&] { LOG_SHORT(logger); });
        run("jspdlog without ids, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const jspdlog::json_logger logger("bench", std::make_shared<discard_sink>());
        run("jspdlog, message", [&] { LOG_SHORT(logger); });
        run("jspdlog, 2 fields + message",
            [&] { logger.info({"user", user, "status", 200}, "request {} handled in {} ms", 42, 7); });
        run("jspdlog, sentence", [&] { LOG_SENTENCE(logger); });
        run("jspdlog, 2 fields + sentence", [&] {
            logger.info(
                {"user", user, "status", 200},
                "lost the connection to {}, trying again in {} seconds (attempt {} of {})",
                "db1.example.com",
                5,
                2,
                10
            );
        });
        run("jspdlog, sentence with a quoted name", [&] { LOG_QUOTED(logger); });
    }

    group = "file (basic_file_sink_mt)";
    rounds = (iterations / 10) + 1;
    const std::filesystem::path path = std::filesystem::temp_directory_path() / "jspdlog_overhead.log";
    const auto file_sink = [&] {
        constexpr bool TRUNCATE = true;
        return std::make_shared<spdlog::sinks::basic_file_sink_mt>(jspdlog::to_filename(path), TRUNCATE);
    };
    {
        spdlog::logger logger("bench", file_sink());
        run("spdlog default pattern, message", [&] { LOG_SHORT(logger); });
        run("spdlog default pattern, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const auto sink = file_sink();
        sink->set_formatter(pattern(TEXT_PATTERN_WITH_IDS));
        spdlog::logger logger("bench", sink);
        run("spdlog text pattern with ids, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const jspdlog::json_logger logger("bench", file_sink(), options_without_ids());
        run("jspdlog without ids, sentence", [&] { LOG_SENTENCE(logger); });
    }
    {
        const jspdlog::json_logger logger("bench", file_sink());
        run("jspdlog, message", [&] { LOG_SHORT(logger); });
        run("jspdlog, sentence", [&] { LOG_SENTENCE(logger); });
    }
    std::error_code ignored; // a file that stays in the temporary directory does no harm
    std::filesystem::remove(path, ignored);

    std::printf("| Stage | Case | ns per call | bytes |\n");
    std::printf("| ----- | ---- | ----------: | ----: |\n");
    for (const auto &r : results)
    {
        // A file sink does not count what it writes.
        const std::string bytes = r.bytes_per_call != 0 ? std::to_string(r.bytes_per_call) : "-";
        std::printf("| %s | %s | %.1f | %s |\n", r.group.c_str(), r.name.c_str(), r.ns_per_call, bytes.c_str());
    }
    std::printf("\n%zu iterations per repeat, best of %d, one thread.\n", iterations, REPEATS);
    return g_bytes == 0 ? 1 : 0;
}
