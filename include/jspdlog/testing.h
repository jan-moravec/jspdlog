/**
 * @file
 * @brief A sink that keeps lines in memory, so that tests can check what code logs.
 *
 * Give the code under test a logger made by jspdlog::testing::make_capture_logger and compare the lines of its
 * capture_sink with what you expect. The default options leave out the header fields that change from run to run, so a
 * line can be compared as a whole. The header needs nothing beyond spdlog. It does not parse the lines: use a JSON
 * library for that.
 *
 * @code
 * #include <jspdlog/testing.h>
 *
 * TEST_CASE("checkout logs the order id")
 * {
 *     auto [log, sink] = jspdlog::testing::make_capture_logger();
 *     checkout(log, order{42});
 *     CHECK(sink->last() == R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})");
 * }
 * @endcode
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/base_sink.h>

#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

/** @brief Helpers for tests of code that logs. */
namespace jspdlog::testing
{

/**
 * @brief A sink that keeps every formatted line in memory, without the line terminator.
 *
 * It keeps what its formatter writes. make_capture_logger gives it a json_formatter; give a sink that you create on its
 * own one with install_json_formatter, or let a json_logger constructor install it. Carriage returns and line feeds at
 * the end of a line are removed. Every member may be called while other threads log.
 */
class capture_sink : public spdlog::sinks::base_sink<std::mutex>
{
public:
    /** @brief A copy of the lines, oldest first. */
    [[nodiscard]] std::vector<std::string> lines() const
    {
        const std::scoped_lock lock(lines_mutex_);
        return lines_;
    }

    /** @brief The newest line, or an empty string when there is none. */
    [[nodiscard]] std::string last() const
    {
        const std::scoped_lock lock(lines_mutex_);
        return lines_.empty() ? std::string{} : lines_.back();
    }

    /** @brief Removes every line. */
    void clear()
    {
        const std::scoped_lock lock(lines_mutex_);
        lines_.clear();
    }

protected:
    /** @brief Formats and keeps one line. */
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        std::string line(formatted.data(), formatted.size());
        while (!line.empty() && (line.back() == '\n' || line.back() == '\r'))
        {
            line.pop_back();
        }
        const std::scoped_lock lock(lines_mutex_);
        lines_.push_back(std::move(line));
    }

    /** @brief Nothing to flush. */
    void flush_() override {}

private:
    /** @brief Guards lines_. The mutex of base_sink cannot be locked in a const member. */
    mutable std::mutex lines_mutex_;
    /** @brief The lines, oldest first. */
    std::vector<std::string> lines_;
};

/**
 * @brief The default json_options without the fields that change from run to run: no timestamp, process or thread.
 * Lines end in a line feed on every platform.
 */
[[nodiscard]] inline json_options stable_options()
{
    json_options options;
    options.timestamp_key = std::nullopt;
    options.process_key = std::nullopt;
    options.thread_key = std::nullopt;
    options.eol = "\n";
    return options;
}

/** @brief A logger and the sink that keeps its lines, as make_capture_logger returns them. */
struct capture
{
    /** @brief The logger to hand to the code under test. */
    json_logger logger;
    /** @brief The sink of the logger. */
    std::shared_ptr<capture_sink> sink;
};

/**
 * @brief A logger at level trace, which writes every call, with a new capture_sink.
 *
 * Throws std::invalid_argument when the options would write a key twice or hold a key that escaping would change.
 */
[[nodiscard]] inline capture
make_capture_logger(std::string name = "test", const json_options &options = stable_options())
{
    auto sink = std::make_shared<capture_sink>();
    json_logger logger(std::move(name), sink, options);
    logger.set_level(level::trace);
    return {std::move(logger), std::move(sink)};
}

} // namespace jspdlog::testing
