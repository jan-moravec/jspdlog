// Smallest possible consumer of jspdlog, as an installed package (install_smoke) and through add_subdirectory next to
// the project's own spdlog (subdirectory_smoke). The test is "this file builds and runs", plus checks: invalid UTF-8 is
// replaced, and the consumer can set JSPDLOG_ACTIVE_LEVEL for its own target.

#include <jspdlog/factories.h>
#include <jspdlog/jspdlog.h>
#include <jspdlog/macros.h>
#include <jspdlog/presets.h>
#include <jspdlog/testing.h>

#include <spdlog/sinks/ostream_sink.h>

#include <cstdio>
#include <exception>
#include <memory>
#include <sstream>
#include <string>

static_assert(JSPDLOG_ACTIVE_LEVEL == SPDLOG_LEVEL_INFO, "the consumer's JSPDLOG_ACTIVE_LEVEL must reach the header");

int main()
{
    try
    {
        std::ostringstream out;
        const jspdlog::json_logger logger("install_smoke", std::make_shared<spdlog::sinks::ostream_sink_mt>(out));
        logger.info(jspdlog::fields{"ok", true}, "hello {}", "world");
        logger.info("bad \xFF byte");
        // The logger writes every level, so only JSPDLOG_ACTIVE_LEVEL can remove this call.
        logger.spdlog_logger()->set_level(jspdlog::level::trace);
        JSPDLOG_DEBUG(logger, "removed at compile time");
        const std::string text = out.str();
        if (text.find("removed at compile time") != std::string::npos)
        {
            (void)std::fputs("a call below JSPDLOG_ACTIVE_LEVEL was written\n", stderr);
            return 1;
        }
        if (text.find("bad \xEF\xBF\xBD byte") == std::string::npos)
        {
            (void)std::fputs("invalid UTF-8 was not replaced\n", stderr);
            return 1;
        }
        // The optional headers are installed next to the core and link against the installed spdlog.
        const auto capture = jspdlog::testing::make_capture_logger();
        capture.logger.info("captured");
        if (capture.sink->last() != R"({"logger":"test","level":"info","message":"captured"})")
        {
            (void)std::fputs("the capture sink did not keep the line\n", stderr);
            return 1;
        }
        jspdlog::make_stdout_logger("install_smoke").info("installed");
        return 0;
    }
    catch (const std::exception &e)
    {
        (void)std::fputs(e.what(), stderr);
        return 1;
    }
    catch (...)
    {
        return 1;
    }
}
