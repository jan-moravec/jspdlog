/**
 * @file
 * @brief An spdlog error handler that reports logging errors as JSON lines.
 *
 * error_handler writes each error as one JSON line to a stream or a sink, configured with error_report_options, and
 * counts the errors, which error_count returns. It never logs through spdlog, so a failing sink cannot recurse, it does
 * not throw, and it drops reports that follow each other too closely. Install it on any spdlog::logger with
 * set_error_handler, or pass it to a factory of jspdlog/factories.h, which installs one by default.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace jspdlog
{

/** @brief Where and how an error_handler reports. */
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
    /**
     * @brief Where the line goes when sink is null. When both are null, reports are discarded. The line ends in one
     * line feed whatever format.eol says, which a stream in text mode writes as the platform's line ending.
     */
    std::FILE *stream = stderr;
    /** @brief Reports closer together than this are counted and dropped, as spdlog's default handler does. */
    std::chrono::milliseconds min_interval = std::chrono::seconds{1};
    /**
     * @brief Key of the number of dropped reports, which the report after them carries, to stream and to a sink alike.
     *
     * error_handler throws std::invalid_argument when it is one of the reserved_keys of format, or when it is not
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

    /** @brief Counts one error. */
    void count() noexcept { errors_.fetch_add(1, std::memory_order_relaxed); }

    /** @brief The errors counted. */
    [[nodiscard]] std::uint64_t error_count() const noexcept { return errors_.load(std::memory_order_relaxed); }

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
        // One line feed, whatever eol is: a stream in text mode, such as stderr on Windows, turns it into the
        // platform's line ending, and would turn a CR LF into CR CR LF.
        // A line that is all CR and LF, which a json_formatter never writes, gives npos, and npos + 1 is 0.
        line.resize(std::string_view{line.data(), line.size()}.find_last_not_of("\r\n") + 1);
        line.push_back('\n');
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
    /** @brief The errors counted, outside the mutex so that reading it never waits for a report. */
    std::atomic<std::uint64_t> errors_{0};
};
} // namespace detail

/**
 * @brief An spdlog error handler that writes each error as one JSON line and counts the errors.
 *
 * It never logs through spdlog, so a failing sink cannot make it recurse or deadlock. It does not throw: if the report
 * itself fails, it writes a short plain-text line to stderr. Pass it to a factory in factory_options::error_handler,
 * install it with spdlog::logger::set_error_handler, or set it in the config of an spdlog v2 async_sink. It converts to
 * spdlog::err_handler implicitly. Like any error handler, it must not be used so that its report sink is a sink of the
 * logger it serves, and a handler of your own must not log through that logger.
 *
 * A report is a payload with the token of the module that makes the handler, so a report sink must be one that this
 * module owns, as json_logger describes.
 *
 * Reports closer together than min_interval are not written; the next one carries their number under
 * error_report_options::dropped_key. Copies share this state and the count, so a copy that spdlog holds and the one you
 * keep agree, and there is no global state. A thread-pool worker or async_sink thread may call the handler, and a mutex
 * of its own serializes the reports. One handler may serve several loggers: it then keeps one total, and its reports
 * carry the name it was made with. A moved-from handler reports nothing and counts 0.
 *
 * @code
 * const jspdlog::error_handler errors(logger.name());
 * logger.spdlog_logger()->set_error_handler(errors);
 * // {"timestamp":"...","logger":"app","level":"error","dropped":3,"message":"Failed writing to file ..."}
 * if (errors.error_count() > 0) { ... }
 * @endcode
 */
class error_handler
{
public:
    /**
     * @brief Makes a handler whose reports carry logger_name. Throws std::invalid_argument when the options of the
     * report would write a key twice or hold a key that escaping would change, the dropped key included.
     */
    explicit error_handler(std::string logger_name, error_report_options options = {})
        : state_(std::make_shared<detail::error_reporter>(std::move(logger_name), std::move(options)))
    {
    }

    /** @brief Counts the error and reports it. spdlog calls this. */
    void operator()(const std::string &what) const noexcept
    {
        if (!state_)
        {
            return;
        }
        state_->count();
        try
        {
            state_->report(what);
        }
        catch (...)
        {
            // Last resort: a failure while reporting must not leave the logging call, nor log again.
            static_cast<void>(std::fputs("jspdlog: the error handler failed\n", stderr));
        }
    }

    /**
     * @brief The number of times the handler was called, which includes reports dropped by min_interval and reports
     * discarded because sink and stream are both null. So a null stream makes a silent counter.
     *
     * It does not count lines that an async overflow policy drops, which spdlog counts itself, or placeholders written
     * for a value, exception or message that failed, so 0 does not mean that nothing was lost. spdlog v1 calls the
     * handler twice for a sink that throws something other than a std::exception, and for a handler that throws while
     * it handles a sink error.
     */
    [[nodiscard]] std::uint64_t error_count() const noexcept { return state_ ? state_->error_count() : 0; }

private:
    /** @brief The state that copies share. Null after a move. */
    std::shared_ptr<detail::error_reporter> state_;
};

} // namespace jspdlog
