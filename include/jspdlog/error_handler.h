/**
 * @file
 * @brief An spdlog error handler that reports logging errors as JSON lines.
 *
 * make_error_handler returns a handler that writes each error as one JSON line to a stream or a sink, configured with
 * error_report_options. It never logs through spdlog, so a failing sink cannot recurse, it does not throw, and it
 * counts and drops reports that follow each other too closely. jspdlog/factories.h installs it on the loggers it makes.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace jspdlog
{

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
     * make_error_handler throws std::invalid_argument when it is one of the reserved_keys of format, or when it is not
     * written as it is given, which keeps the line written to stream free of duplicates. It cannot see the options of a
     * sink. A debug build reports a key that is reserved there through the check that a json_formatter makes of every
     * line. A report that a max_line_size cuts keeps its message before this field, so a long one can leave the number
     * out.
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
        if (!is_plain_key(options_.dropped_key))
        {
            changed_option_key(options_.dropped_key);
        }
        for (const std::string &key : reserved_keys(options_.format))
        {
            if (key == options_.dropped_key)
            {
                duplicate_option_key(options_.dropped_key);
            }
        }
        dropped_field_ = ",\"" + options_.dropped_key + "\":";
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
            [&](spdlog::memory_buf_t &out) {
                if (earlier > 0)
                {
                    append(out, dropped_field_);
                    append_int(out, earlier);
                }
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
 * them. Making the handler throws std::invalid_argument when the options of the report would write a key twice or hold
 * a key that escaping would change, the dropped key included.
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
        try
        {
            state->report(what);
        }
        catch (...)
        {
            // Last resort: a failure while reporting must not leave the logging call, nor log again.
            static_cast<void>(std::fputs("jspdlog: the error handler failed\n", stderr));
        }
    };
}

} // namespace jspdlog
