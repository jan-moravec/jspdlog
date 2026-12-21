// The factories of jspdlog/factories.h. What the stdout and stderr loggers write is covered by the examples, whose
// output CI parses: spdlog does not expose the formatter of a sink. The async tests also run under TSan.

#include <jspdlog/factories.h>

#include "test_support.h"

#include <spdlog/sinks/base_sink.h>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

using test_support::capture_sink;
using test_support::deterministic_options;

namespace
{

#if JSPDLOG_SPDLOG_V2
using spdlog_overflow_policy = spdlog::sinks::async_sink::overflow_policy;
#else
using spdlog_overflow_policy = spdlog::async_overflow_policy;
#endif

// A sink that throws on every line, standing in for a full disk.
class failing_sink final : public spdlog::sinks::base_sink<std::mutex>
{
protected:
    void sink_it_(const spdlog::details::log_msg & /*msg*/) override { throw spdlog::spdlog_ex("disk full"); }
    void flush_() override {}
};

// A capture sink that holds the worker thread until it is opened, so that lines stay in the queue.
class gated_sink final : public capture_sink
{
public:
    void open()
    {
        {
            const std::scoped_lock lock(gate_mutex_);
            open_ = true;
        }
        changed_.notify_all();
    }

    // Blocks until the worker holds a line at the gate, so the queue is empty and nothing leaves it until open.
    void wait_until_held()
    {
        std::unique_lock lock(gate_mutex_);
        changed_.wait(lock, [this] { return held_; });
    }

protected:
    void sink_it_(const spdlog::details::log_msg &msg) override
    {
        {
            std::unique_lock lock(gate_mutex_);
            held_ = true;
            changed_.notify_all();
            changed_.wait(lock, [this] { return open_; });
        }
        capture_sink::sink_it_(msg);
    }

private:
    std::mutex gate_mutex_;
    std::condition_variable changed_;
    bool held_ = false;
    bool open_ = false;
};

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

int descriptor_of(std::FILE *file)
{
#ifdef _WIN32
    return _fileno(file);
#else
    return fileno(file);
#endif
}

int duplicate(int descriptor)
{
#ifdef _WIN32
    return _dup(descriptor);
#else
    return dup(descriptor);
#endif
}

void redirect(int from, int to)
{
#ifdef _WIN32
    static_cast<void>(_dup2(from, to));
#else
    static_cast<void>(dup2(from, to));
#endif
}

void close_descriptor(int descriptor)
{
#ifdef _WIN32
    static_cast<void>(_close(descriptor));
#else
    static_cast<void>(close(descriptor));
#endif
}

// Sends standard error to a temporary file until finish, which returns what was written.
class stderr_capture
{
public:
    stderr_capture()
        : file_(open_temp_file())
    {
        REQUIRE(file_ != nullptr);
        static_cast<void>(std::fflush(stderr));
        saved_ = duplicate(descriptor_of(stderr));
        redirect(descriptor_of(file_), descriptor_of(stderr));
    }
    stderr_capture(const stderr_capture &) = delete;
    stderr_capture &operator=(const stderr_capture &) = delete;
    ~stderr_capture()
    {
        restore_();
        if (file_ != nullptr)
        {
            static_cast<void>(std::fclose(file_));
        }
    }

    std::string finish()
    {
        restore_();
        REQUIRE(std::fseek(file_, 0, SEEK_SET) == 0);
        std::string text;
        for (int c = std::fgetc(file_); c != EOF; c = std::fgetc(file_))
        {
            text.push_back(static_cast<char>(c));
        }
        return text;
    }

private:
    void restore_()
    {
        if (saved_ >= 0)
        {
            static_cast<void>(std::fflush(stderr));
            redirect(saved_, descriptor_of(stderr));
            close_descriptor(saved_);
            saved_ = -1;
        }
    }

    std::FILE *file_;
    int saved_ = -1;
};

// A directory of its own under the temporary directory, removed with its contents.
class temp_directory
{
public:
    temp_directory()
        : path_(
              std::filesystem::temp_directory_path() /
              ("jspdlog_factories_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))
          )
    {
        std::filesystem::create_directories(path_);
    }
    temp_directory(const temp_directory &) = delete;
    temp_directory &operator=(const temp_directory &) = delete;
    ~temp_directory()
    {
        std::error_code ignored;
        std::filesystem::remove_all(path_, ignored);
    }

    [[nodiscard]] const std::filesystem::path &path() const { return path_; }

private:
    std::filesystem::path path_;
};

std::vector<std::string> read_lines(const std::filesystem::path &path)
{
    std::ifstream in(path);
    std::vector<std::string> lines;
    for (std::string line; std::getline(in, line);)
    {
        lines.push_back(line);
    }
    return lines;
}

// What reaches standard error when a logger fails to write: a failing sink replaces the sinks of the logger that make
// returns.
template <typename Make>
std::string report_of_failing_sink(const Make &make)
{
    stderr_capture capture;
    {
        const jspdlog::json_logger logger = make();
        auto &sinks = logger.spdlog_logger()->sinks();
        sinks.assign(1, std::make_shared<failing_sink>());
        CHECK_NOTHROW(logger.info("line"));
    }
    return capture.finish();
}

// The line of logger "app" with deterministic options for info({"n", n}, "line").
std::string numbered_line(int n)
{
    return R"({"logger":"app","level":"info","n":)" + std::to_string(n) + R"(,"message":"line"})";
}

// Logs 100 numbered lines into a queue of four while the worker holds the first, then returns what reached the sink.
std::vector<std::string> overflow(jspdlog::overflow_policy policy)
{
    const auto sink = std::make_shared<gated_sink>();
    {
        jspdlog::async_options async;
        async.queue_size = 4;
        async.overflow = policy;
        const auto logger = jspdlog::make_async_logger("app", {sink}, deterministic_options(), async);
        logger.info({"n", 0}, "line");
        // Once the worker holds line 0, the queue fills from line 1 and no slot frees up before the gate opens.
        sink->wait_until_held();
        for (int i = 1; i < 100; ++i)
        {
            logger.info({"n", i}, "line");
        }
        sink->open();
    }
    return sink->lines;
}

} // namespace

TEST_CASE("factories: the console loggers write through spdlog's thread-safe sinks", "[factories]")
{
    const auto out = jspdlog::make_stdout_logger("app");
    CHECK(out.name() == "app");
    CHECK(out.log_level() == jspdlog::level::info);
    REQUIRE(out.spdlog_logger()->sinks().size() == 1);
    const auto out_sink = out.spdlog_logger()->sinks().front();
    CHECK(std::dynamic_pointer_cast<spdlog::sinks::stdout_sink_mt>(out_sink) != nullptr);

    const auto err = jspdlog::make_stderr_logger("errors");
    CHECK(err.name() == "errors");
    REQUIRE(err.spdlog_logger()->sinks().size() == 1);
    const auto err_sink = err.spdlog_logger()->sinks().front();
    CHECK(std::dynamic_pointer_cast<spdlog::sinks::stderr_sink_mt>(err_sink) != nullptr);
}

TEST_CASE("factories: the file logger appends, or truncates when asked", "[factories]")
{
    const temp_directory dir;
    const auto path = dir.path() / "sub" / "app.log";
    const auto write = [&](int n, jspdlog::file_options file) {
        const auto logger = jspdlog::make_file_logger("app", path.string(), file, deterministic_options());
        logger.info({"n", n}, "line");
    };

    write(0, {}); // creates the missing directory
    write(1, {});
    CHECK(read_lines(path) == std::vector<std::string>{numbered_line(0), numbered_line(1)});

    jspdlog::file_options truncate;
    truncate.truncate = true;
    write(2, truncate);
    CHECK(read_lines(path) == std::vector<std::string>{numbered_line(2)});
}

TEST_CASE("factories: the file factories take a path, a string, a wide string and a literal", "[factories]")
{
    const temp_directory dir;
    const auto &base = dir.path();
    const auto line = [](const std::filesystem::path &file) { return read_lines(file).size(); };

    {
        const auto path = base / "path.log";
        jspdlog::make_file_logger("app", path, {}, deterministic_options()).info("line");
        CHECK(line(path) == 1);
    }
    {
        const std::string name = (base / "string.log").string();
        jspdlog::make_rotating_file_logger("app", name, {}, deterministic_options()).info("line");
        CHECK(line(base / "string.log") == 1);
    }
    {
        const std::wstring name = (base / "wide.log").wstring();
        jspdlog::make_daily_file_logger("app", name, {}, deterministic_options()).info("line");
        const auto today = std::count_if(
            std::filesystem::directory_iterator(base), std::filesystem::directory_iterator(), [](const auto &entry) {
                return entry.path().filename().string().rfind("wide_", 0) == 0;
            }
        );
        CHECK(today == 1);
    }
    {
        const auto before = std::filesystem::current_path();
        std::filesystem::current_path(base);
        try
        {
            jspdlog::make_file_logger("app", "literal.log", {}, deterministic_options()).info("line");
        }
        catch (...)
        {
            std::filesystem::current_path(before);
            throw;
        }
        std::filesystem::current_path(before);
        CHECK(line(base / "literal.log") == 1);
    }
}

TEST_CASE("factories: to_filename keeps an ASCII name as it is", "[factories]")
{
    const std::filesystem::path path = std::filesystem::path("logs") / "app.log";
    const std::filesystem::path back = jspdlog::to_filename(path);
    CHECK(back == path);
}

namespace
{
// Czech and Japanese letters, which no single Western code page holds.
std::filesystem::path non_ansi_name()
{
    // UTF-16, because a path converts it to the native form without the locale, which is ASCII on Linux.
    return {u"P\u0159\u00edli\u0161 \u017elu\u0165ou\u010dk\u00fd \u65e5\u672c\u8a9e.log"};
}

// Whether spdlog opens a name that the ANSI code page may not hold.
bool spdlog_opens_any_name()
{
#if defined(_WIN32) && !JSPDLOG_SPDLOG_V2 && !defined(SPDLOG_WCHAR_FILENAMES)
    return GetACP() == CP_UTF8;
#else
    return true;
#endif
}
} // namespace

TEST_CASE(
    "factories: a name outside the code page works, or throws spdlog_ex where spdlog cannot open it", "[factories]"
)
{
    const temp_directory dir;
    const auto path = dir.path() / non_ansi_name();
    if (spdlog_opens_any_name())
    {
        {
            const auto logger = jspdlog::make_file_logger("app", path, {}, deterministic_options());
            logger.info("line");
        }
        CHECK(std::filesystem::exists(path));
    }
    else
    {
        CHECK_THROWS_AS(jspdlog::make_file_logger("app", path), spdlog::spdlog_ex);
        CHECK_THROWS_AS(jspdlog::make_rotating_file_logger("app", path), spdlog::spdlog_ex);
        CHECK_THROWS_AS(jspdlog::make_daily_file_logger("app", path), spdlog::spdlog_ex);
        CHECK_THROWS_AS(jspdlog::to_filename(path), spdlog::spdlog_ex);
    }
}

TEST_CASE("factories: the rotating file logger writes JSON lines and rotates", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    {
        // Each line is longer than half of max_size, so every line after the first starts a new file.
        const auto logger = jspdlog::make_rotating_file_logger("app", base, {64, 5}, deterministic_options());
        for (int i = 0; i < 3; ++i)
        {
            logger.info({"n", i}, "line");
        }
    }
    CHECK(read_lines(dir.path() / "app.log") == std::vector<std::string>{numbered_line(2)});
    CHECK(read_lines(dir.path() / "app.1.log") == std::vector<std::string>{numbered_line(1)});
    CHECK(read_lines(dir.path() / "app.2.log") == std::vector<std::string>{numbered_line(0)});
    CHECK_FALSE(std::filesystem::exists(dir.path() / "app.3.log"));
}

TEST_CASE("factories: rotate_on_open rotates a file that exists when the logger is made", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    constexpr std::size_t MAX_SIZE = 1024 * 1024;
    const auto write = [&](int n, bool rotate_on_open) {
        jspdlog::rotating_options rotation{MAX_SIZE, 2};
        rotation.rotate_on_open = rotate_on_open;
        const auto logger = jspdlog::make_rotating_file_logger("app", base, rotation, deterministic_options());
        logger.info({"n", n}, "line");
    };

    write(0, false);
    write(1, false); // appends
    CHECK(read_lines(dir.path() / "app.log") == std::vector<std::string>{numbered_line(0), numbered_line(1)});
    CHECK_FALSE(std::filesystem::exists(dir.path() / "app.1.log"));

    write(2, true);
    CHECK(read_lines(dir.path() / "app.log") == std::vector<std::string>{numbered_line(2)});
    CHECK(read_lines(dir.path() / "app.1.log") == std::vector<std::string>{numbered_line(0), numbered_line(1)});
}

TEST_CASE("factories: the rotating file logger has default sizes and rejects a size of 0", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    const jspdlog::rotating_options defaults;
    CHECK(defaults.max_size == std::size_t{10} * 1024 * 1024);
    CHECK(defaults.max_files == 5);
    CHECK_FALSE(defaults.rotate_on_open);
    {
        const auto logger = jspdlog::make_rotating_file_logger("app", base);
        logger.info("line");
    }
    CHECK(read_lines(dir.path() / "app.log").size() == 1);

    jspdlog::rotating_options no_size;
    no_size.max_size = 0;
    CHECK_THROWS_AS(jspdlog::make_rotating_file_logger("app", base, no_size), spdlog::spdlog_ex);
}

namespace
{

// The files of a directory, sorted by name.
std::vector<std::filesystem::path> files_in(const std::filesystem::path &directory)
{
    std::vector<std::filesystem::path> files;
    for (const auto &entry : std::filesystem::directory_iterator(directory))
    {
        files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end());
    return files;
}

// The file that the daily sink of a logger writes to.
std::filesystem::path daily_file_of(const jspdlog::json_logger &logger)
{
    const auto sink =
        std::dynamic_pointer_cast<spdlog::sinks::daily_file_sink_mt>(logger.spdlog_logger()->sinks().front());
    REQUIRE(sink != nullptr);
    return std::filesystem::path{sink->filename()};
}

} // namespace

TEST_CASE("factories: the daily file logger writes JSON lines to the file of the day", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    std::filesystem::path file;
    {
        const auto logger = jspdlog::make_daily_file_logger("app", base, {}, deterministic_options());
        CHECK(logger.name() == "app");
        logger.info({"n", 0}, "line");
        file = daily_file_of(logger);
    }
    // app_2026-11-23.log
    const std::string name = file.filename().string();
    CHECK(name.size() == std::string("app_0000-00-00.log").size());
    CHECK(name.rfind("app_", 0) == 0);
    CHECK(file.extension() == ".log");
    CHECK(files_in(dir.path()).size() == 1);
    CHECK(read_lines(file) == std::vector<std::string>{numbered_line(0)});
}

TEST_CASE("factories: truncate empties the file of the day", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    const auto write = [&](int n, bool truncate) {
        jspdlog::daily_options daily;
        daily.truncate = truncate;
        const auto logger = jspdlog::make_daily_file_logger("app", base, daily, deterministic_options());
        logger.info({"n", n}, "line");
        return daily_file_of(logger);
    };

    write(0, false);
    const std::filesystem::path file = write(1, false); // appends
    CHECK(read_lines(file) == std::vector<std::string>{numbered_line(0), numbered_line(1)});
    CHECK(write(2, true) == file);
    CHECK(read_lines(file) == std::vector<std::string>{numbered_line(2)});
}

TEST_CASE("factories: max_files keeps that many daily files", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    jspdlog::daily_options daily;
    daily.max_files = 2;
    {
        const auto logger = jspdlog::make_daily_file_logger("app", base, daily, deterministic_options());
        logger.info({"n", 0}, "line");
        // Lines of the next days, given to the sink with their time.
        const auto sink = logger.spdlog_logger()->sinks().front();
        for (int day = 1; day <= 3; ++day)
        {
            spdlog::details::log_msg msg("app", jspdlog::level::info, "later");
            msg.time += std::chrono::hours(24 * day);
            sink->log(msg);
        }
    }
    const std::vector<std::filesystem::path> files = files_in(dir.path());
    REQUIRE(files.size() == 2);
    const std::vector<std::string> later = {R"({"logger":"app","level":"info","message":"later"})"};
    CHECK(read_lines(files[0]) == later);
    CHECK(read_lines(files[1]) == later);
}

TEST_CASE("factories: the daily file logger rejects a time that is not of a day", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    for (const auto &[hour, minute] : {std::pair{24, 0}, std::pair{-1, 0}, std::pair{0, 60}, std::pair{0, -1}})
    {
        jspdlog::daily_options daily;
        daily.rotation_hour = hour;
        daily.rotation_minute = minute;
        INFO(hour << ':' << minute);
        CHECK_THROWS_AS(jspdlog::make_daily_file_logger("app", base, daily), spdlog::spdlog_ex);
    }
    jspdlog::daily_options last;
    last.rotation_hour = 23;
    last.rotation_minute = 59;
    CHECK_NOTHROW(jspdlog::make_daily_file_logger("app", base, last));
    auto options = deterministic_options();
    options.level_key = "logger";
    CHECK_THROWS_AS(jspdlog::make_daily_file_logger("app", base, {}, options), std::invalid_argument);
}

TEST_CASE("factories: every sync factory reports a failing sink as JSON on standard error", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    auto options = deterministic_options();
    options.level_key = "severity";
    // spdlog v1 appends the call site to the message, so only the start is compared.
    const std::string expected = R"({"logger":"app","severity":"error","message":"disk full)";

    CHECK(report_of_failing_sink([&] { return jspdlog::make_stdout_logger("app", options); }).find(expected) == 0);
    CHECK(report_of_failing_sink([&] { return jspdlog::make_stderr_logger("app", options); }).find(expected) == 0);
    const auto rotating = [&] { return jspdlog::make_rotating_file_logger("app", base, {1024, 1}, options); };
    const auto file = [&] { return jspdlog::make_file_logger("app", base, {}, options); };
    CHECK(report_of_failing_sink(file).find(expected) == 0);
    CHECK(report_of_failing_sink(rotating).find(expected) == 0);
}

TEST_CASE("factories: a do-nothing error_handler silences a sync factory", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    jspdlog::factory_options factory;
    factory.error_handler = [](const std::string &) {};

    CHECK(report_of_failing_sink([&] { return jspdlog::make_stdout_logger("app", {}, factory); }).empty());
    CHECK(report_of_failing_sink([&] { return jspdlog::make_stderr_logger("app", {}, factory); }).empty());
    const auto rotating = [&] { return jspdlog::make_rotating_file_logger("app", base, {1024, 1}, {}, factory); };
    const auto file = [&] { return jspdlog::make_file_logger("app", base, {}, {}, factory); };
    CHECK(report_of_failing_sink(file).empty());
    CHECK(report_of_failing_sink(rotating).empty());
}

TEST_CASE("factories: an error_handler passed to a sync factory counts sink errors", "[factories]")
{
    jspdlog::error_report_options report;
    report.stream = nullptr;
    const jspdlog::error_handler errors("app", report);
    jspdlog::factory_options factory;
    factory.error_handler = errors;

    CHECK(report_of_failing_sink([&] { return jspdlog::make_stdout_logger("app", {}, factory); }).empty());
    CHECK(report_of_failing_sink([&] { return jspdlog::make_stderr_logger("app", {}, factory); }).empty());
    CHECK(errors.error_count() == 2);
}

TEST_CASE("factories: a handler that throws is called once by a sync factory's logger", "[factories]")
{
    int calls = 0;
    jspdlog::factory_options factory;
    factory.error_handler = [&calls](const std::string &) {
        ++calls;
        throw std::runtime_error("handler failed");
    };
    CHECK(report_of_failing_sink([&] { return jspdlog::make_stdout_logger("app", {}, factory); }).empty());
    CHECK(calls == 1);
}

TEST_CASE("factories: every factory rejects options that write a key twice", "[factories]")
{
    const temp_directory dir;
    const std::string base = (dir.path() / "app.log").string();
    auto options = deterministic_options();
    options.message_key = "level";
    jspdlog::factory_options silent;
    silent.error_handler = [](const std::string &) {};
    CHECK_THROWS_AS(jspdlog::make_stdout_logger("app", options), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::make_stderr_logger("app", options, silent), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::make_rotating_file_logger("app", base, {1024, 1}, options), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::make_file_logger("app", base, {}, options), std::invalid_argument);
    CHECK_THROWS_AS(jspdlog::make_async_logger("app", {}, options), std::invalid_argument);
}

TEST_CASE("factories: async_options carries the settings of every factory", "[factories][async]")
{
    jspdlog::async_options async;
    async.error_handler = [](const std::string &) {};
    const jspdlog::factory_options &common = async;
    CHECK(common.error_handler);
    CHECK(async.queue_size == 8192U);
}

TEST_CASE("factories: an async logger writes every queued line before its worker stops", "[factories][async]")
{
    constexpr int LINES = 1000;
    const auto sink = std::make_shared<gated_sink>();
    std::thread opener;
    {
        const auto logger = jspdlog::make_async_logger("app", {sink}, deterministic_options());
        for (int i = 0; i < LINES; ++i)
        {
            logger.info({"n", i}, "line");
        }
        // Opened while the destructor of the logger below is waiting for the worker, with the lines still queued.
        opener = std::thread([&sink] {
            std::this_thread::sleep_for(std::chrono::milliseconds{50});
            sink->open();
        });
    }
    // Read before the thread is joined: the logger's destructor alone must have waited for every line.
    const std::vector<std::string> lines = sink->lines;
    opener.join();
    REQUIRE(lines.size() == LINES);
    for (int i = 0; i < LINES; ++i)
    {
        CHECK(lines[static_cast<std::size_t>(i)] == numbered_line(i));
    }
}

TEST_CASE("factories: an async logger keeps the order when calls wait for space", "[factories][async]")
{
    constexpr int LINES = 1000;
    const auto sink = std::make_shared<capture_sink>();
    {
        jspdlog::async_options async;
        async.queue_size = 8;
        const auto logger = jspdlog::make_async_logger("app", {sink}, deterministic_options(), async);
        for (int i = 0; i < LINES; ++i)
        {
            logger.info({"n", i}, "line");
        }
    }
    REQUIRE(sink->lines.size() == LINES);
    for (int i = 0; i < LINES; ++i)
    {
        CHECK(sink->lines[static_cast<std::size_t>(i)] == numbered_line(i));
    }
}

TEST_CASE("factories: every sink of an async logger writes JSON lines with default options", "[factories][async]")
{
    const auto first = std::make_shared<capture_sink>();
    const auto second = std::make_shared<capture_sink>();
    {
        const auto logger = jspdlog::make_async_logger("app", {first, second});
        logger.info({"n", 1}, "line");
        logger.spdlog_logger()->warn("plain {}", "spdlog");
    }
    for (const auto &sink : {first, second})
    {
        REQUIRE(sink->lines.size() == 2);
        for (const std::string &line : sink->lines)
        {
            CHECK(test_support::is_single_json_object(line));
            CHECK(line.find(R"("timestamp":)") != std::string::npos);
        }
        CHECK(sink->lines[0].find(R"("n":1,"message":"line")") != std::string::npos);
        CHECK(sink->lines[1].find(R"("message":"plain spdlog")") != std::string::npos);
    }
}

TEST_CASE("factories: children and spdlog_logger pointers keep the worker alive", "[factories][async]")
{
    const auto sink = std::make_shared<capture_sink>();
    std::shared_ptr<spdlog::logger> handle;
    {
        std::optional<jspdlog::json_logger> child;
        {
            const auto root = jspdlog::make_async_logger("app", {sink}, deterministic_options());
            child.emplace(root.with({"child", true}));
        }
        child->info("from the child");
        handle = child->spdlog_logger();
    }
    handle->info("from the pointer");
    handle.reset();
    REQUIRE(sink->lines.size() == 2);
    CHECK(sink->lines[0] == R"({"logger":"app","level":"info","child":true,"message":"from the child"})");
    CHECK(sink->lines[1] == R"({"logger":"app","level":"info","message":"from the pointer"})");
}

TEST_CASE("factories: an async logger reports a failing sink as JSON on standard error", "[factories][async]")
{
    auto options = deterministic_options();
    options.level_key = "severity";
    std::string reported;
    {
        stderr_capture capture;
        {
            const auto logger = jspdlog::make_async_logger("app", {std::make_shared<failing_sink>()}, options);
            CHECK_NOTHROW(logger.info("line"));
        }
        reported = capture.finish();
    }
    // spdlog v1 appends the call site to the message, so only the start is compared.
    CHECK(reported.find(R"({"logger":"app","severity":"error","message":"disk full)") == 0);
}

TEST_CASE("factories: an async logger reports errors of the calling thread as JSON too", "[factories][async]")
{
    const auto sink = std::make_shared<capture_sink>();
    std::string reported;
    {
        stderr_capture capture;
        {
            const auto logger = jspdlog::make_async_logger("app", {sink}, deterministic_options());
            CHECK_NOTHROW(logger.info("{}", test_support::bad_alloc_when_formatted{}));
        }
        reported = capture.finish();
    }
    CHECK(sink->lines.empty());
    CHECK(reported.find(R"({"logger":"app","level":"error","message":")") == 0);
}

TEST_CASE("factories: a do-nothing error_handler silences an async logger", "[factories][async]")
{
    std::string reported;
    {
        stderr_capture capture;
        {
            jspdlog::async_options async;
            async.error_handler = [](const std::string &) {};
            const auto logger = jspdlog::make_async_logger("app", {std::make_shared<failing_sink>()}, {}, async);
            logger.info("line");
        }
        reported = capture.finish();
    }
    CHECK(reported.empty());
}

TEST_CASE("factories: an error_handler counts the errors of the worker and the caller", "[factories][async]")
{
    jspdlog::error_report_options report;
    report.stream = nullptr;
    const jspdlog::error_handler errors("app", report);
    {
        jspdlog::async_options async;
        async.error_handler = errors;
        const auto logger = jspdlog::make_async_logger("app", {std::make_shared<failing_sink>()}, {}, async);
        logger.info("on the worker");
        logger.info("{}", test_support::bad_alloc_when_formatted{});
    }
    CHECK(errors.error_count() == 2);
}

TEST_CASE("factories: a handler that throws does not end an async logger", "[factories][async]")
{
    std::atomic<int> calls{0};
    {
        jspdlog::async_options async;
        async.error_handler = [&calls](const std::string &) {
            ++calls;
            throw std::runtime_error("handler failed");
        };
        const auto logger = jspdlog::make_async_logger("app", {std::make_shared<failing_sink>()}, {}, async);
        logger.info("a");
        logger.flush();
        logger.info("b");
    }
    CHECK(calls == 2);
}

TEST_CASE("factories: overrun_oldest keeps the newest lines of a full queue", "[factories][async]")
{
    const std::vector<std::string> lines = overflow(jspdlog::overflow_policy::overrun_oldest);
    // The queue of four, plus the line the worker may already hold.
    REQUIRE_FALSE(lines.empty());
    CHECK(lines.size() <= 5);
    CHECK(lines.back() == numbered_line(99));
}

TEST_CASE("factories: discard_new keeps the oldest lines, where spdlog has it", "[factories][async]")
{
    if constexpr (jspdlog::detail::has_discard_new_v<spdlog_overflow_policy>)
    {
        const std::vector<std::string> lines = overflow(jspdlog::overflow_policy::discard_new);
        REQUIRE_FALSE(lines.empty());
        CHECK(lines.size() <= 5);
        CHECK(lines.front() == numbered_line(0));
        CHECK(lines.back() != numbered_line(99));
    }
    else
    {
        jspdlog::async_options async;
        async.overflow = jspdlog::overflow_policy::discard_new;
        CHECK_THROWS_AS(jspdlog::make_async_logger("app", {}, {}, async), std::invalid_argument);
    }
}

TEST_CASE("factories: make_async_logger rejects a null sink and a queue size spdlog cannot take", "[factories][async]")
{
    const auto sink = std::make_shared<capture_sink>();
    CHECK_THROWS_AS(jspdlog::make_async_logger("app", {sink, nullptr}), std::invalid_argument);
    jspdlog::async_options async;
    async.queue_size = 0;
    CHECK_THROWS_AS(jspdlog::make_async_logger("app", {sink}, {}, async), std::invalid_argument);
#if JSPDLOG_SPDLOG_V2
    async.queue_size = spdlog::sinks::async_sink::max_queue_size;
    CHECK_NOTHROW(jspdlog::make_async_logger("app", {sink}, {}, async));
    async.queue_size = spdlog::sinks::async_sink::max_queue_size + 1;
    CHECK_THROWS_AS(jspdlog::make_async_logger("app", {sink}, {}, async), std::invalid_argument);
#endif
}

TEST_CASE("factories: the last copy of an async logger may go away on any thread", "[factories][async]")
{
    constexpr int THREADS = 4;
    constexpr int LINES_PER_THREAD = 250;
    const auto sink = std::make_shared<capture_sink>();
    std::vector<std::thread> threads;
    {
        jspdlog::async_options async;
        async.queue_size = 16;
        const auto root = jspdlog::make_async_logger("app", {sink}, deterministic_options(), async);
        for (int t = 0; t < THREADS; ++t)
        {
            // Each thread holds the only copies but this one, which goes away first, so a logging thread joins the
            // worker.
            threads.emplace_back([logger = root.with({"t", t})] {
                for (int i = 0; i < LINES_PER_THREAD; ++i)
                {
                    logger.info({"n", i}, "line");
                }
            });
        }
    }
    for (std::thread &thread : threads)
    {
        thread.join();
    }
    REQUIRE(sink->lines.size() == static_cast<std::size_t>(THREADS * LINES_PER_THREAD));
    std::vector<int> next(THREADS, 0);
    for (const std::string &line : sink->lines)
    {
        bool matched = false;
        for (int t = 0; t < THREADS && !matched; ++t)
        {
            const std::string expected = R"({"logger":"app","level":"info","t":)" + std::to_string(t) + R"(,"n":)" +
                                         std::to_string(next[static_cast<std::size_t>(t)]) + R"(,"message":"line"})";
            if (line == expected)
            {
                ++next[static_cast<std::size_t>(t)];
                matched = true;
            }
        }
        CAPTURE(line);
        CHECK(matched);
    }
}

TEST_CASE("factories: a clone of an async logger's spdlog::logger", "[factories][async]")
{
    const auto sink = std::make_shared<capture_sink>();
    std::shared_ptr<spdlog::logger> clone;
    std::string reported;
    {
        stderr_capture capture;
        {
            const auto logger = jspdlog::make_async_logger("app", {sink}, deterministic_options());
            clone = logger.spdlog_logger()->clone("clone");
        }
        CHECK_NOTHROW(clone->info("after the logger"));
        clone.reset();
        reported = capture.finish();
    }
#if JSPDLOG_SPDLOG_V2
    // The clone shares the async_sink, which owns the worker, so the line is written.
    REQUIRE(sink->lines.size() == 1);
    CHECK(sink->lines[0] == R"({"logger":"clone","level":"info","message":"after the logger"})");
    CHECK(reported.empty());
#else
    // The clone only observes the thread pool, which went away with the logger: the line is reported, not written.
    CHECK(sink->lines.empty());
    CHECK(reported.find(R"({"logger":"app","level":"error","message":")") == 0);
#endif
}
