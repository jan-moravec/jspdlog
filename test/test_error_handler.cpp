// jspdlog::error_handler: it counts errors and reports a failure as one JSON line without calling back
// into spdlog. These tests run under a CTest timeout, so a handler that deadlocks shows up as a timeout.

#include <jspdlog/error_handler.h>
#include <jspdlog/jspdlog.h>

#include "test_support.h"

#include <spdlog/sinks/base_sink.h>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#if JSPDLOG_SPDLOG_V2
#include <spdlog/sinks/async_sink.h>
#else
#include <spdlog/async.h>
#endif

#include <array>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>

using test_support::capture_sink;
using test_support::deterministic_options;

namespace
{

// A sink that throws on every line, standing in for a full disk.
class failing_sink final : public spdlog::sinks::base_sink<std::mutex>
{
protected:
    void sink_it_(const spdlog::details::log_msg & /*msg*/) override { throw spdlog::spdlog_ex("disk full"); }
    void flush_() override {}
};

// A capture sink that counts its flushes.
class flush_counting_sink final : public capture_sink
{
public:
    int flushes = 0;

protected:
    void flush_() override { ++flushes; }
};

// A capture sink that throws while fail is set, standing in for a report sink that recovers.
class flaky_sink final : public capture_sink
{
public:
    bool fail = false;

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        if (fail)
        {
            throw spdlog::spdlog_ex("report sink down");
        }
        capture_sink::sink_it_(msg);
    }
};

// Whether a report line is {"logger":"app","level":"error",<extra>"message":"disk full"}. spdlog v1 appends the call
// site, " [file(line)]", to the message of a call that has one, so there the message only has to start with the text.
bool is_disk_full_report(const std::string &line, const std::string &extra = {})
{
    const std::string head = R"({"logger":"app","level":"error",)" + extra + R"("message":"disk full)";
    const std::string tail = R"("})";
#if JSPDLOG_SPDLOG_V2
    return line == head + tail;
#else
    return line.size() >= head.size() + tail.size() && line.compare(0, head.size(), head) == 0 &&
           line.compare(line.size() - tail.size(), tail.size(), tail) == 0;
#endif
}

// std::tmpfile is deprecated on MSVC, which has tmpfile_s.
std::FILE *open_temp_file()
{
#ifdef _MSC_VER
    std::FILE *file = nullptr;
    return tmpfile_s(&file) == 0 ? file : nullptr;
#else
    // NOLINTNEXTLINE(bugprone-unsafe-functions): tmpfile_s is not in the standard library of Linux or macOS
    return std::tmpfile();
#endif
}

// A capture sink with a json_formatter, which receives the reports.
std::shared_ptr<capture_sink> make_report_sink()
{
    auto report = std::make_shared<capture_sink>();
    jspdlog::install_json_formatter(*report, deterministic_options());
    return report;
}

jspdlog::error_report_options report_to(
    const std::shared_ptr<capture_sink> &report, std::chrono::milliseconds min_interval = std::chrono::milliseconds{0}
)
{
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.sink = report;
    options.min_interval = min_interval;
    return options;
}

// A sink that throws something else than a std::exception, on every line and on flush.
class int_throwing_sink final : public spdlog::sinks::base_sink<std::mutex>
{
protected:
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): something else than a std::exception
    void sink_it_(const spdlog::details::log_msg & /*msg*/) override { throw 42; }
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): the same
    void flush_() override { throw 42; }
};

// A json_logger line passes spdlog its finished text, which spdlog v1 handles in one catch, so the handler runs once.
constexpr int CALLS_FOR_A_RETHROW = 1;

// A logger on one sink whose handler counts its calls in calls.
jspdlog::json_logger counting_logger(spdlog::sink_ptr sink, int &calls)
{
    jspdlog::json_logger logger("app", std::move(sink), deterministic_options());
    logger.spdlog_logger()->set_error_handler([&calls](const std::string & /*what*/) { ++calls; });
    return logger;
}

// Logs when it is destroyed.
struct logs_on_destruction
{
    explicit logs_on_destruction(const jspdlog::json_logger &log)
        : logger(log)
    {
    }
    const jspdlog::json_logger &logger; // NOLINT(cppcoreguidelines-avoid-const-or-ref-data-members)
    logs_on_destruction(const logs_on_destruction &) = delete;
    logs_on_destruction &operator=(const logs_on_destruction &) = delete;
    logs_on_destruction(logs_on_destruction &&) = delete;
    logs_on_destruction &operator=(logs_on_destruction &&) = delete;
    ~logs_on_destruction() { logger.info({"k", 1}, "unwinding"); }
};

} // namespace

TEST_CASE("error handler: a handler that throws does not leave the logging call", "[error_handler]")
{
    int calls = 0;
    const jspdlog::json_logger logger("app", std::make_shared<failing_sink>(), deterministic_options());
    logger.spdlog_logger()->set_error_handler([&calls](const std::string & /*what*/) {
        ++calls;
        throw std::runtime_error("handler failed");
    });
    logger.info("x");
    CHECK(calls == CALLS_FOR_A_RETHROW);
}

TEST_CASE("error handler: a sink that throws an int does not leave the logging call", "[error_handler]")
{
    int calls = 0;
    const auto logger = counting_logger(std::make_shared<int_throwing_sink>(), calls);
    logger.info("x");
    CHECK(calls == CALLS_FOR_A_RETHROW);
}

TEST_CASE("error handler: a std::exception of a sink is reported once", "[error_handler]")
{
    int calls = 0;
    const auto logger = counting_logger(std::make_shared<failing_sink>(), calls);
    logger.info("x");
    CHECK(calls == 1);
}

TEST_CASE("error handler: a flush that throws an int returns", "[error_handler]")
{
    int calls = 0;
    const auto logger = counting_logger(std::make_shared<int_throwing_sink>(), calls);
    logger.flush();
    CHECK(calls >= 1);
}

TEST_CASE("error handler: a destructor may log through a failing sink while the stack unwinds", "[error_handler]")
{
    int calls = 0;
    const auto logger = counting_logger(std::make_shared<int_throwing_sink>(), calls);
    const auto raise = [&logger] {
        const logs_on_destruction guard{logger};
        throw std::logic_error("original");
    };
    CHECK_THROWS_AS(raise(), std::logic_error);
    CHECK(calls == CALLS_FOR_A_RETHROW);
}

TEST_CASE("error handler: error_count counts every call", "[error_handler]")
{
    SECTION("reports dropped by min_interval")
    {
        const auto report = make_report_sink();
        const jspdlog::error_handler handler("app", report_to(report, std::chrono::hours{1}));
        handler("a");
        handler("b");
        handler("c");
        CHECK(report->lines.size() == 1);
        CHECK(handler.error_count() == 3);
    }
    SECTION("reports discarded with neither a sink nor a stream")
    {
        jspdlog::error_report_options options;
        options.stream = nullptr;
        const jspdlog::error_handler handler("app", options);
        handler("a");
        handler("b");
        CHECK(handler.error_count() == 2);
    }
}

TEST_CASE("error handler: copies share the count, and a moved-from handler is inert", "[error_handler]")
{
    const auto report = make_report_sink();
    jspdlog::error_handler handler("app", report_to(report));
    const spdlog::err_handler copy = handler;
    copy("a");
    CHECK(handler.error_count() == 1);

    const jspdlog::error_handler moved = std::move(handler);
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move,hicpp-invalid-access-moved)
    handler("b");
    // NOLINTNEXTLINE(bugprone-use-after-move,clang-analyzer-cplusplus.Move,hicpp-invalid-access-moved)
    CHECK(handler.error_count() == 0);
    CHECK(moved.error_count() == 1);
    CHECK(report->lines.size() == 1);
}

TEST_CASE("error handler: reports a failing sink as one JSON line and does not throw", "[error_handler]")
{
    const auto failing = std::make_shared<failing_sink>();
    const auto report = make_report_sink();
    const jspdlog::json_logger logger("app", failing, deterministic_options());
    logger.spdlog_logger()->set_error_handler(jspdlog::error_handler(logger.name(), report_to(report)));

    CHECK_NOTHROW(logger.info("x"));
    REQUIRE(report->lines.size() == 1);
    CHECK(is_disk_full_report(report->last()));
    CHECK(test_support::is_single_json_object(report->last()));
}

TEST_CASE("error handler: the message is escaped", "[error_handler]")
{
    const auto report = make_report_sink();
    const auto handler = jspdlog::error_handler("app", report_to(report));
    handler("quote \" and\nnewline");
    REQUIRE(report->lines.size() == 1);
    const std::string expected = R"({"logger":"app","level":"error","message":"quote \" and\nnewline"})";
    CHECK(report->last() == expected);
}

TEST_CASE("error handler: a report through a formatter with a limit stays valid", "[error_handler]")
{
    const auto report = std::make_shared<capture_sink>();
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.format.max_line_size = 60;
    options.sink = report;
    options.min_interval = std::chrono::milliseconds{0};
    jspdlog::install_json_formatter(*report, options.format);
    const auto handler = jspdlog::error_handler("app", options);
    handler(std::string(500, 'x'));
    REQUIRE(report->lines.size() == 1);
    CHECK(test_support::is_single_json_object(report->last()));
    CHECK(report->last().size() <= 60U);
}

TEST_CASE("error handler: reports closer together than min_interval are counted", "[error_handler]")
{
    SECTION("within the interval, one line")
    {
        const auto failing = std::make_shared<failing_sink>();
        const auto report = make_report_sink();
        const jspdlog::json_logger logger("app", failing, deterministic_options());
        logger.spdlog_logger()->set_error_handler(
            jspdlog::error_handler(logger.name(), report_to(report, std::chrono::hours{1}))
        );
        logger.info("a");
        logger.info("b");
        logger.info("c");
        CHECK(report->lines.size() == 1);
    }
    SECTION("the next report carries the number of dropped ones")
    {
        const auto failing = std::make_shared<failing_sink>();
        const auto report = make_report_sink();
        const jspdlog::json_logger logger("app", failing, deterministic_options());
        const std::chrono::milliseconds interval{200};
        logger.spdlog_logger()->set_error_handler(jspdlog::error_handler(logger.name(), report_to(report, interval)));
        logger.info("a");
        logger.info("b");
        logger.info("c");
        REQUIRE(report->lines.size() == 1);
        CHECK(is_disk_full_report(report->lines[0]));

        const auto start = std::chrono::steady_clock::now();
        while (std::chrono::steady_clock::now() - start < interval + std::chrono::milliseconds{20})
        {
        }
        logger.info("d");
        REQUIRE(report->lines.size() == 2);
        CHECK(is_disk_full_report(report->lines[1], R"("dropped":2,)"));
        CHECK(test_support::is_single_json_object(report->lines[1]));
    }
}

TEST_CASE("error handler: a report sink that fails too does not recurse or hang", "[error_handler]")
{
    // The report goes to the sink that fails. spdlog v2 calls the handler with its error mutex held, so a handler that
    // logged through the same logger would deadlock here; v1 would recurse until the stack ends.
    const auto failing = std::make_shared<failing_sink>();
    const jspdlog::json_logger logger("app", failing, deterministic_options());
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.sink = failing;
    options.min_interval = std::chrono::milliseconds{0};
    logger.spdlog_logger()->set_error_handler(jspdlog::error_handler(logger.name(), options));

    CHECK_NOTHROW(logger.info("x"));
    CHECK_NOTHROW(logger.info({"k", 1}, "y"));
}

TEST_CASE("error handler: a report that fails is counted as dropped in the next one", "[error_handler]")
{
    const auto report = std::make_shared<flaky_sink>();
    jspdlog::install_json_formatter(*report, deterministic_options());
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.sink = report;
    options.min_interval = std::chrono::milliseconds{0};
    const auto handler = jspdlog::error_handler("app", options);
    report->fail = true;
    CHECK_NOTHROW(handler("a"));
    CHECK_NOTHROW(handler("b"));
    report->fail = false;
    handler("c");
    handler("d");
    REQUIRE(report->lines.size() == 2);
    CHECK(report->lines[0] == R"({"logger":"app","level":"error","dropped":2,"message":"c"})");
    CHECK(report->lines[1] == R"({"logger":"app","level":"error","message":"d"})");
}

TEST_CASE("error handler: the number of dropped reports goes under dropped_key", "[error_handler]")
{
    const auto report = std::make_shared<flaky_sink>();
    jspdlog::install_json_formatter(*report, deterministic_options());
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.sink = report;
    options.min_interval = std::chrono::milliseconds{0};
    options.dropped_key = "skipped_reports";

    const auto handler = jspdlog::error_handler("app", options);
    report->fail = true;
    CHECK_NOTHROW(handler("a"));
    report->fail = false;
    handler("b");
    REQUIRE(report->lines.size() == 1);
    CHECK(report->last() == R"({"logger":"app","level":"error","skipped_reports":1,"message":"b"})");
    CHECK(test_support::is_single_json_object(report->last()));
}

TEST_CASE("error handler: a dropped key that the report cannot have is rejected", "[error_handler]")
{
    jspdlog::error_report_options options;
    options.format = deterministic_options();

    SECTION("the message key")
    {
        options.dropped_key = "message";
    }
    SECTION("a header key")
    {
        options.dropped_key = "level";
    }
    SECTION("the key of a static field")
    {
        options.format.static_fields = {"dropped", 0};
    }
    SECTION("a key with invalid UTF-8")
    {
        options.dropped_key = "dropped\xFE";
    }
    SECTION("a key with a quote")
    {
        options.dropped_key = "dropped \"reports\"";
    }

    CHECK_THROWS_AS(jspdlog::error_handler("app", options), std::invalid_argument);
}

TEST_CASE("error handler: a dropped key may be a key that is off or the error key", "[error_handler]")
{
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    // The report has no timestamp with these options, and no exception.
    options.dropped_key = GENERATE("timestamp", "error");
    CHECK_NOTHROW(jspdlog::error_handler("app", options));
}

TEST_CASE("error handler: the handler itself never throws", "[error_handler]")
{
    const auto failing = std::make_shared<failing_sink>();
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.sink = failing;
    options.min_interval = std::chrono::milliseconds{0};
    const spdlog::err_handler handler = jspdlog::error_handler("app", options);
    CHECK_NOTHROW(handler("a"));
    CHECK_NOTHROW(handler("b"));
}

TEST_CASE("error handler: writes to a stream when there is no sink", "[error_handler]")
{
    std::FILE *file = open_temp_file();
    REQUIRE(file != nullptr);
    {
        jspdlog::error_report_options options;
        options.format = deterministic_options();
        options.stream = file;
        options.min_interval = std::chrono::milliseconds{0};
        const auto failing = std::make_shared<failing_sink>();
        const jspdlog::json_logger logger("app", failing, deterministic_options());
        logger.spdlog_logger()->set_error_handler(jspdlog::error_handler(logger.name(), options));
        logger.info("x");
    }
    REQUIRE(std::fseek(file, 0, SEEK_SET) == 0);
    std::string text;
    std::array<char, 256> chunk{};
    std::size_t n = 0;
    while ((n = std::fread(chunk.data(), 1, chunk.size(), file)) > 0)
    {
        text.append(chunk.data(), n);
    }
    static_cast<void>(std::fclose(file));
    REQUIRE(!text.empty());
    CHECK(text.back() == '\n');
    text.pop_back();
    CHECK(is_disk_full_report(text));
}

TEST_CASE("error handler: with neither a sink nor a stream, reports are discarded", "[error_handler]")
{
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.stream = nullptr;
    options.min_interval = std::chrono::milliseconds{0};
    const auto failing = std::make_shared<failing_sink>();
    const jspdlog::json_logger logger("app", failing, deterministic_options());
    logger.spdlog_logger()->set_error_handler(jspdlog::error_handler(logger.name(), options));
    CHECK_NOTHROW(logger.info("x"));
    CHECK_NOTHROW(logger.info("y"));
}

TEST_CASE("error handler: a report sink is flushed after each report", "[error_handler]")
{
    const auto report = std::make_shared<flush_counting_sink>();
    const auto handler = jspdlog::error_handler("app", report_to(report));
    handler("x");
    CHECK(report->lines.size() == 1);
    CHECK(report->flushes == 1);
    handler("y");
    CHECK(report->lines.size() == 2);
    CHECK(report->flushes == 2);
}

TEST_CASE("error handler: a report sink whose level filters reports out gets none", "[error_handler]")
{
    const auto report = std::make_shared<flush_counting_sink>();
    report->set_level(jspdlog::level::off);
    const auto handler = jspdlog::error_handler("app", report_to(report));
    handler("x");
    CHECK(report->lines.empty());
    CHECK(report->flushes == 0);
    CHECK(handler.error_count() == 1);
    report->set_level(jspdlog::level::err);
    handler("y");
    CHECK(report->lines.size() == 1);
    CHECK(report->flushes == 1);
}

TEST_CASE("error handler: a stream line ends in one line feed whatever eol is", "[error_handler]")
{
    const std::string eol = GENERATE(as<std::string>{}, "", "\n", "\r\n", "\n\r\n");
    CAPTURE(eol);
    std::FILE *file = open_temp_file();
    REQUIRE(file != nullptr);
    jspdlog::error_report_options options;
    options.format = deterministic_options();
    options.format.eol = eol;
    options.stream = file;
    options.min_interval = std::chrono::milliseconds{0};
    const auto handler = jspdlog::error_handler("app", options);
    handler("x");
    REQUIRE(std::fseek(file, 0, SEEK_SET) == 0);
    std::array<char, 256> chunk{};
    const std::size_t n = std::fread(chunk.data(), 1, chunk.size(), file);
    static_cast<void>(std::fclose(file));
    CHECK(std::string(chunk.data(), n) == "{\"logger\":\"app\",\"level\":\"error\",\"message\":\"x\"}\n");
}

#if JSPDLOG_SPDLOG_V2
TEST_CASE("error handler: an async_sink reports from its worker", "[error_handler]")
{
    const auto report = make_report_sink();
    {
        spdlog::sinks::async_sink::config config;
        config.sinks.push_back(std::make_shared<failing_sink>());
        config.custom_err_handler = jspdlog::error_handler("app", report_to(report));
        const jspdlog::json_logger logger(
            "app", std::make_shared<spdlog::sinks::async_sink>(std::move(config)), deterministic_options()
        );
        logger.info("x");
        // Destroying the sink drains its queue and joins its worker.
    }
    REQUIRE(report->lines.size() == 1);
    CHECK(is_disk_full_report(report->last()));
}
#else
TEST_CASE("error handler: an async logger reports from its worker", "[error_handler]")
{
    const auto report = make_report_sink();
    {
        auto pool = std::make_shared<spdlog::details::thread_pool>(64, 1);
        const auto async = std::make_shared<spdlog::async_logger>(
            "app", std::make_shared<failing_sink>(), pool, spdlog::async_overflow_policy::block
        );
        jspdlog::install_json_formatter(*async, deterministic_options());
        const auto logger = jspdlog::json_logger::wrap(async);
        async->set_error_handler(jspdlog::error_handler("app", report_to(report)));
        logger.info("x");
        pool.reset(); // The pool drains its queue before its worker stops.
    }
    REQUIRE(report->lines.size() == 1);
    CHECK(is_disk_full_report(report->last()));
}
#endif
