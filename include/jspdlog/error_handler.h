/**
 * @file
 * @brief An spdlog error handler that reports logging errors as JSON lines.
 *
 * error_handler writes each error as one JSON line to a stream or a sink, and counts the errors. error_report_options
 * sets where and how it writes, and error_count returns the count. It never logs through spdlog, so a failing sink
 * cannot make it call itself again. It does not throw, and it skips reports that come too close together. Install it on
 * any spdlog::logger with set_error_handler, or pass it to a factory of jspdlog/factories.h. The factories install one
 * by default.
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
     * @brief The keys and time format of a report written to stream, including the process and thread keys. A report
     * written to a sink uses the options of that sink's formatter instead.
     */
    // A braced initializer here makes GCC 14 give a false -Wmaybe-uninitialized warning for the optional members.
    json_options format = json_options();
    /**
     * @brief A sink to write reports to, or null to write them to stream. It must not be a sink of the logger that
     * fails. The sink writes reports with its own formatter, so install a json_formatter on it with
     * install_json_formatter.
     */
    spdlog::sink_ptr sink;
    /**
     * @brief Where reports go when sink is null. When both are null, reports are discarded. A report ends in a single
     * line feed, whatever format.eol says, and a stream in text mode writes it as the platform's line ending.
     */
    std::FILE *stream = stderr;
    /** @brief Reports closer together than this are counted and skipped, as in spdlog's default handler. */
    std::chrono::milliseconds min_interval = std::chrono::seconds{1};
    /**
     * @brief The key of the number of skipped reports, which the next written report carries. It applies to a stream
     * and a sink alike.
     *
     * error_handler throws std::invalid_argument if this key is one of the reserved_keys of format, or if escaping
     * would change it. That keeps a report written to stream free of duplicate keys. error_handler cannot see the
     * options of a sink. If the key is reserved there, the report has the key twice, and the on_duplicate_key of those
     * options is called for it. So terminate_on_duplicate_key ends the program then, and with a function that throws,
     * no later report with a number reaches the sink. When max_line_size shortens a report, the message is kept before
     * this field, so a long report can lose the number.
     */
    std::string dropped_key = "dropped";
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief The state and work of an error handler, shared by all copies of the handler and guarded by its own mutex. */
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

    /** @brief Writes one report, or counts it as skipped if the last report was too recent. */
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
        // This report counts as skipped until it is written. If writing it throws, the next report carries it in its
        // count.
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
            if (options_.sink->should_log(level::err))
            {
                options_.sink->log(msg);
                options_.sink->flush();
            }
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
        // End the line with one line feed, whatever eol says. A stream in text mode, such as stderr on Windows, turns
        // it into the platform's line ending, and would turn CR LF into CR CR LF. A line made only of CR and LF, which
        // a json_formatter never writes, gives npos, and npos + 1 is 0.
        line.resize(std::string_view{line.data(), line.size()}.find_last_not_of("\r\n") + 1);
        line.push_back('\n');
        // A failing stream is ignored, because there is nowhere left to report it.
        static_cast<void>(std::fwrite(line.data(), 1, line.size(), options_.stream));
        static_cast<void>(std::fflush(options_.stream));
        dropped_ = 0;
    }

private:
    /** @brief Serializes reports from several threads independently of spdlog's error-handler mutex. */
    std::mutex mutex_;
    /** @brief Writes the line to a stream. */
    json_formatter formatter_;
    /** @brief The logger name of the report. */
    std::string name_;
    /** @brief The options the handler was made with. */
    error_report_options options_;
    /** @brief The start of the dropped field, which is a comma, the quoted key and a colon. */
    std::string dropped_field_;
    /** @brief When the last report was written. */
    std::chrono::steady_clock::time_point last_;
    /** @brief Whether a report was written yet. The first report is never skipped. */
    bool reported_ = false;
    /** @brief The number of reports skipped since the last written one. */
    std::size_t dropped_ = 0;
    /** @brief The errors counted. It is kept outside the mutex, so reading it never waits for a report. */
    std::atomic<std::uint64_t> errors_{0};
};
} // namespace detail

/**
 * @brief An spdlog error handler that writes each error as one JSON line and counts the errors.
 *
 * It never logs through spdlog, so a failing sink cannot make it call itself again or deadlock. It does not throw. If
 * writing a report fails, it writes a short plain-text line to stderr instead. It converts to spdlog::err_handler
 * implicitly. Pass it to a factory in factory_options::error_handler, install it with
 * spdlog::logger::set_error_handler, or set it in the config of an spdlog v2 async_sink. Its report sink must not be a
 * sink of the logger it serves.
 *
 * A report is a payload with the token of the module that creates the handler. So the report sink must belong to that
 * module, as json_logger describes.
 *
 * Reports closer together than min_interval are not written, and the next written report carries their number under
 * error_report_options::dropped_key. Copies share this state and the count, so the copy that spdlog holds and the copy
 * you keep agree, without any global state. A thread-pool worker or an async_sink thread may call the handler, and its
 * own mutex serializes the reports. One handler can serve several loggers. It then keeps one total, and its reports
 * carry the name it was created with. A moved-from handler reports nothing and counts 0.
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
     * @brief Creates a handler whose reports carry logger_name.
     *
     * Throws std::invalid_argument if the report options would write a key twice, or contain a key that escaping would
     * change, including the dropped key.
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
            // Last resort. A failure while reporting must not escape the logging call, and must not log again.
            static_cast<void>(std::fputs("jspdlog: the error handler failed\n", stderr));
        }
    }

    /**
     * @brief The number of times the handler was called.
     *
     * This includes reports skipped because of min_interval, and reports discarded because sink and stream are both
     * null or because the level of the sink filters them out. So a null stream turns the handler into a silent counter.
     * It does not count lines that an async overflow policy drops, which spdlog counts itself, or the placeholders
     * written for a value, exception or message that failed. So 0 does not mean that nothing was lost. For a formatted
     * call made directly on the spdlog::logger, spdlog v1 calls the handler twice when a sink throws something other
     * than a std::exception, or when a handler throws while it handles a sink error. A json_logger line counts once,
     * unless the spdlog v1 backtrace is enabled, which makes it such a formatted call.
     */
    [[nodiscard]] std::uint64_t error_count() const noexcept { return state_ ? state_->error_count() : 0; }

private:
    /** @brief The state that copies share. Null after a move. */
    std::shared_ptr<detail::error_reporter> state_;
};

} // namespace jspdlog
