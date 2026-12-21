/**
 * @file
 * @brief Functions that create a json_logger with a stdout, stderr, file, rotating file, daily file or async sink.
 *
 * Each factory creates what the logger needs and returns an ordinary json_logger. Nothing is registered with spdlog,
 * and no default logger or global thread pool is used, so everything lives exactly as long as the logger and its
 * copies. Each factory takes the json_options right after the arguments of its sink, and its factory_options last, or
 * async_options for make_async_logger. Unless factory_options::error_handler names another handler, the logger reports
 * its errors as JSON lines on standard error, with the keys of its json_options.
 *
 * make_async_logger gives its logger its own worker thread. With spdlog v1 that is a thread pool of one thread, and
 * with spdlog v2 an async_sink. The last copy of the logger writes what is queued and stops the thread.
 *
 * Like the json_logger constructors, every factory throws std::invalid_argument if its json_options would write a key
 * twice, or contain a key that escaping would change.
 *
 * The file factories take a std::filesystem::path, so a string, a wide string or a path all work. With spdlog v1 on
 * Windows, names are narrow unless spdlog is built with SPDLOG_WCHAR_FILENAMES, and then a name that the ANSI code page
 * cannot represent makes the factory throw spdlog::spdlog_ex. The macro must come from the build of spdlog itself, as
 * its CMake option or in tweakme.h. Defining it only in your own project does not match a prebuilt spdlog. Use
 * to_filename to give a path to a file sink that you create yourself.
 *
 * spdlog's file sinks are safe for several threads, but not for several processes. When one process rotates the file,
 * the others do not know about it. Let one process write each file, or give each process its own file name, for example
 * with the process id in it.
 *
 * @code
 * #include <jspdlog/factories.h>
 *
 * const auto logger = jspdlog::make_stdout_logger("app");
 * logger.info({"port", 8080}, "listening");
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/error_handler.h>
#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/daily_file_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#if JSPDLOG_SPDLOG_V2
#include <spdlog/sinks/async_sink.h>
#else
#include <spdlog/async_logger.h>
#include <spdlog/details/thread_pool.h>
#endif

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace jspdlog
{

/** @brief Settings that every factory takes. */
struct factory_options
{
    /**
     * @brief Receives every error of the logger, such as a failed write, including errors on an async worker thread.
     *
     * Empty means an error_handler with the logger's name and json_options, which writes JSON lines to standard error.
     * Pass an error_handler to read its error_count, or a lambda that does nothing to turn reports off. A handler must
     * not log through this logger. What a handler throws is ignored.
     */
    spdlog::err_handler error_handler;
};

/** @brief How make_file_logger opens its file. */
struct file_options
{
    /** @brief Whether an existing file is emptied when it is opened, instead of appended to. */
    bool truncate = false;
};

/** @brief When make_rotating_file_logger starts a new file, and how many old ones it keeps. */
struct rotating_options
{
    /** @brief The default of max_size, which is 10 MiB. */
    static constexpr std::size_t DEFAULT_MAX_SIZE = std::size_t{10} * 1024 * 1024;
    /** @brief The default of max_files. */
    static constexpr std::size_t DEFAULT_MAX_FILES = 5;

    /** @brief The size in bytes past which the file is rotated. spdlog throws for 0. */
    std::size_t max_size = DEFAULT_MAX_SIZE;
    /** @brief The number of old files kept besides the current one. They are numbered from 1, the newest. */
    std::size_t max_files = DEFAULT_MAX_FILES;
    /** @brief Whether an existing file is rotated when the logger is created, so that each run starts an empty file. */
    bool rotate_on_open = false;
};

/** @brief When make_daily_file_logger starts a new file, and how many it keeps. */
struct daily_options
{
    /** @brief The hour of the local time, 0 to 23, at which the file of the next day begins. */
    int rotation_hour = 0;
    /** @brief The minute of that hour, 0 to 59. */
    int rotation_minute = 0;
    /** @brief Whether an existing file is emptied when it is opened, instead of appended to. */
    bool truncate = false;
    /**
     * @brief The number of files kept, including the current one. Older files are deleted, and 0 keeps every file.
     * Files from earlier runs count if their days follow one another up to today.
     */
    std::uint16_t max_files = 0;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/**
 * @brief Returns the error handler of a factory's logger.
 *
 * That is the given handler, wrapped so that it cannot throw. Without one, it is an error_handler that writes JSON
 * lines to standard error with the keys of the logger's options. Creating that handler throws std::invalid_argument if
 * the options would write a key twice, or contain a key that escaping would change.
 */
inline spdlog::err_handler
factory_error_handler(const std::string &logger_name, const json_options &options, const spdlog::err_handler &given)
{
    if (!given)
    {
        error_report_options report;
        report.format = options;
        return jspdlog::error_handler(logger_name, std::move(report));
    }
    return [given](const std::string &what) noexcept {
        try
        {
            given(what);
        }
        // NOLINTNEXTLINE(bugprone-empty-catch): on the worker thread of spdlog v1 it would end the program
        catch (...)
        {
        }
    };
}

/**
 * @brief Returns the path as a narrow or wide name, whichever the spdlog filename_t is.
 *
 * A wide name comes from native, so it is exact. A narrow name comes from string, which is in the ANSI code page on
 * Windows. Throws spdlog::spdlog_ex if the code page cannot represent the name.
 */
template <typename Filename>
Filename convert_filename(const std::filesystem::path &path)
{
    if constexpr (std::is_same_v<Filename, std::filesystem::path>)
    {
        return path;
    }
    else if constexpr (std::is_same_v<Filename, std::filesystem::path::string_type>)
    {
        return path.native();
    }
    else
    {
        try
        {
            return path.string();
        }
        catch (const std::system_error &)
        {
            throw spdlog::spdlog_ex(
                "jspdlog: the file name does not fit the ANSI code page, so spdlog needs SPDLOG_WCHAR_FILENAMES"
            );
        }
    }
}

/** @brief Returns a json_logger on one sink, which writes on the calling thread. */
inline json_logger
make_sync_logger(std::string name, spdlog::sink_ptr sink, const json_options &options, const factory_options &factory)
{
    spdlog::err_handler on_error = factory_error_handler(name, options, factory.error_handler);
    json_logger logger(std::move(name), std::move(sink), options);
    logger.spdlog_logger()->set_error_handler(std::move(on_error));
    return logger;
}

} // namespace detail

/**
 * @brief Returns the path in the form that spdlog's file sinks take, for a sink that you create yourself.
 *
 * With spdlog v2 that is the path. With spdlog v1 it is the native name when spdlog's filename_t is the native string
 * type, which is every POSIX system and Windows with SPDLOG_WCHAR_FILENAMES, so the name stays exact. Otherwise it is a
 * narrow name in the ANSI code page. Throws spdlog::spdlog_ex if that code page cannot represent the name.
 *
 * @code
 * auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(jspdlog::to_filename(path), false);
 * @endcode
 */
[[nodiscard]] inline spdlog::filename_t to_filename(const std::filesystem::path &path)
{
    return detail::convert_filename<spdlog::filename_t>(path);
}

/**
 * @brief Returns a logger that writes JSON lines to standard output, through spdlog's thread-safe stdout sink.
 *
 * The sink has no colors, because a JSON line has nothing to color.
 */
[[nodiscard]] inline json_logger
make_stdout_logger(std::string name, const json_options &options = {}, const factory_options &factory = {})
{
    return detail::make_sync_logger(
        std::move(name), std::make_shared<spdlog::sinks::stdout_sink_mt>(), options, factory
    );
}

/** @brief Returns a logger that writes JSON lines to standard error, through spdlog's thread-safe stderr sink. */
[[nodiscard]] inline json_logger
make_stderr_logger(std::string name, const json_options &options = {}, const factory_options &factory = {})
{
    return detail::make_sync_logger(
        std::move(name), std::make_shared<spdlog::sinks::stderr_sink_mt>(), options, factory
    );
}

/**
 * @brief Returns a logger that writes JSON lines to one file, which grows without limit.
 *
 * Use it for a short-lived program, or for a file that logrotate or a log shipper rotates. The sink is spdlog's
 * thread-safe basic_file_sink_mt. It creates missing directories, and appends to an existing file unless file.truncate
 * empties it first. Like spdlog's sink, it throws spdlog::spdlog_ex if the file cannot be opened.
 *
 * @code
 * const auto logger = jspdlog::make_file_logger("app", "logs/app.log");
 * @endcode
 */
[[nodiscard]] inline json_logger make_file_logger(
    std::string name,
    const std::filesystem::path &path,
    const file_options &file = {},
    const json_options &options = {},
    const factory_options &factory = {}
)
{
    auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(to_filename(path), file.truncate);
    return detail::make_sync_logger(std::move(name), std::move(sink), options, factory);
}

/**
 * @brief Returns a logger that writes JSON lines to a file, which is rotated when it would grow past rotation.max_size
 * bytes.
 *
 * The sink is spdlog's thread-safe rotating_file_sink_mt, and it keeps rotation.max_files old files besides the current
 * one. It creates missing directories, and appends to an existing file unless rotation.rotate_on_open rotates it first.
 * Like spdlog's sink, it throws spdlog::spdlog_ex if the file cannot be opened or max_size is 0.
 *
 * @code
 * const auto logger = jspdlog::make_rotating_file_logger("app", "app.log"); // 10 MiB files, 5 old ones kept
 * const auto big = jspdlog::make_rotating_file_logger("big", "big.log", {100 * 1024 * 1024, 3});
 * @endcode
 */
[[nodiscard]] inline json_logger make_rotating_file_logger(
    std::string name,
    const std::filesystem::path &path,
    const rotating_options &rotation = {},
    const json_options &options = {},
    const factory_options &factory = {}
)
{
    auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
        to_filename(path), rotation.max_size, rotation.max_files, rotation.rotate_on_open
    );
    return detail::make_sync_logger(std::move(name), std::move(sink), options, factory);
}

/**
 * @brief Returns a logger that writes JSON lines to one file per day, with the date in the file name.
 *
 * For example, app.log gives app_2026-11-23.log. The sink is spdlog's thread-safe daily_file_sink_mt. A new file begins
 * at the rotation time in daily, in local time. Its name has the date of the line that opens it, so a line logged
 * before the rotation time can go into the file of the previous day. It creates missing directories. Like spdlog's
 * sink, it throws spdlog::spdlog_ex if the file cannot be opened or the rotation time is not a valid time of day.
 *
 * @code
 * const auto logger = jspdlog::make_daily_file_logger("app", "logs/app.log", {2, 30}); // a new file at 02:30
 * @endcode
 */
[[nodiscard]] inline json_logger make_daily_file_logger(
    std::string name,
    const std::filesystem::path &path,
    const daily_options &daily = {},
    const json_options &options = {},
    const factory_options &factory = {}
)
{
    auto sink = std::make_shared<spdlog::sinks::daily_file_sink_mt>(
        to_filename(path), daily.rotation_hour, daily.rotation_minute, daily.truncate, daily.max_files
    );
    return detail::make_sync_logger(std::move(name), std::move(sink), options, factory);
}

/** @brief What a logging call does when the queue of an asynchronous logger is full. */
enum class overflow_policy
{
    /** @brief Wait for space, as spdlog does by default. No line is lost. */
    block,
    /** @brief Drop the oldest queued line to make room. */
    overrun_oldest,
    /** @brief Drop the new line. spdlog 1.12 has no such policy, and make_async_logger throws there. */
    discard_new,
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{
/** @brief The default queue size of async_options, the same as spdlog's own default. */
inline constexpr std::size_t DEFAULT_QUEUE_SIZE = 8192;
} // namespace detail

/** @brief Settings of make_async_logger, which are those of every factory plus the queue. */
struct async_options : factory_options
{
    /** @brief The number of lines the queue holds, at least 1. With spdlog v2 the limit is 250000. */
    std::size_t queue_size = detail::DEFAULT_QUEUE_SIZE;
    /** @brief What a call does when the queue is full. */
    overflow_policy overflow = overflow_policy::block;
};

/** @brief Implementation details. Not part of the public API. */
namespace detail
{

/** @brief Whether an spdlog overflow policy enum has discard_new, which spdlog 1.12 lacks. */
template <typename Policy, typename = void>
inline constexpr bool has_discard_new_v = false;
template <typename Policy>
inline constexpr bool has_discard_new_v<Policy, std::void_t<decltype(Policy::discard_new)>> = true;

/** @brief Returns the same policy in spdlog's enum. Throws std::invalid_argument if this spdlog does not have it. */
template <typename Policy>
Policy to_spdlog_policy(overflow_policy policy)
{
    if (policy == overflow_policy::overrun_oldest)
    {
        return Policy::overrun_oldest;
    }
    if (policy == overflow_policy::discard_new)
    {
        if constexpr (has_discard_new_v<Policy>)
        {
            return Policy::discard_new;
        }
        else
        {
            throw std::invalid_argument("jspdlog: this spdlog has no discard_new overflow policy");
        }
    }
    return Policy::block;
}

#if !JSPDLOG_SPDLOG_V2
/**
 * @brief Owns an spdlog v1 async logger together with its thread pool, which the logger only observes.
 *
 * The logger is declared last, so it is released first. Each queued line also holds the logger, so the logger lives
 * until its last line is written. Then the pool is destroyed. It queues a stop request behind the waiting lines and
 * joins its thread, so every queued line is written first. Queued lines hold the logger but not this object or the
 * pool, so the worker thread never destroys its own pool.
 */
struct owned_async_logger
{
    /** @brief The queue and its worker thread. */
    std::shared_ptr<spdlog::details::thread_pool> pool;
    /** @brief The logger that queues into the pool. */
    std::shared_ptr<spdlog::async_logger> logger;
};
#endif

} // namespace detail

/**
 * @brief Returns a logger whose lines are written to the sinks by its own worker thread.
 *
 * The worker and its queue live as long as the last copy of the logger, including its children and the pointers that
 * spdlog_logger returns. When the last one is destroyed, the queued lines are written to the sinks and the thread is
 * joined. So that destructor can take as long as the sinks need, and it should run before main returns.
 * json_logger::clone keeps the worker alive too, but with spdlog v1, spdlog::logger::clone does not. No global thread
 * pool or registry is used, so spdlog::shutdown does not affect the logger.
 *
 * Values and format arguments are serialized on the calling thread, so nothing captured by reference reaches the
 * worker. flush queues a request behind the waiting lines; it does not wait for the sinks to flush. Throws
 * std::invalid_argument if a sink is null, if queue_size is 0 or above the limit of spdlog v2, or if the overflow
 * policy is not available.
 *
 * @code
 * auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
 *     jspdlog::to_filename("app.log"), 10 * 1024 * 1024, 5);
 * jspdlog::async_options async;
 * async.overflow = jspdlog::overflow_policy::overrun_oldest;
 * const auto logger = jspdlog::make_async_logger("app", {sink}, {}, async);
 * @endcode
 */
[[nodiscard]] inline json_logger make_async_logger(
    std::string name,
    std::vector<spdlog::sink_ptr> sinks,
    const json_options &options = {},
    const async_options &async = {}
)
{
    for (const spdlog::sink_ptr &sink : sinks)
    {
        if (!sink)
        {
            throw std::invalid_argument("jspdlog: sink must not be null");
        }
    }
    if (async.queue_size == 0)
    {
        throw std::invalid_argument("jspdlog: the queue of an async logger must hold at least one line");
    }
#if JSPDLOG_SPDLOG_V2
    if (async.queue_size > spdlog::sinks::async_sink::max_queue_size)
    {
        throw std::invalid_argument("jspdlog: the queue of an async logger holds at most 250000 lines with spdlog v2");
    }
#endif
    const spdlog::err_handler on_error = detail::factory_error_handler(name, options, async.error_handler);

#if JSPDLOG_SPDLOG_V2
    spdlog::sinks::async_sink::config config;
    config.queue_size = async.queue_size;
    config.policy = detail::to_spdlog_policy<spdlog::sinks::async_sink::overflow_policy>(async.overflow);
    config.sinks = std::move(sinks);
    // Sink errors happen on the worker thread, which has its own handler.
    config.custom_err_handler = on_error;
    json_logger logger(std::move(name), std::make_shared<spdlog::sinks::async_sink>(std::move(config)), options);
    // Errors on the calling thread, such as a failed allocation, go to the logger's handler.
    logger.spdlog_logger()->set_error_handler(on_error);
    return logger;
#else
    const auto policy = detail::to_spdlog_policy<spdlog::async_overflow_policy>(async.overflow);
    const auto owner = std::make_shared<detail::owned_async_logger>();
    owner->pool = std::make_shared<spdlog::details::thread_pool>(async.queue_size, std::size_t{1});
    owner->logger =
        std::make_shared<spdlog::async_logger>(std::move(name), sinks.begin(), sinks.end(), owner->pool, policy);
    owner->logger->set_error_handler(on_error);
    // The aliasing constructor. The pointer is the logger, and holding it keeps the whole owner alive.
    const std::shared_ptr<spdlog::logger> handle(owner, owner->logger.get());
    install_json_formatter(*handle, options);
    return json_logger::wrap(handle);
#endif
}

} // namespace jspdlog
