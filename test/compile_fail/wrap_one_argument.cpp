#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/null_sink.h>

// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the valid line must compile. Without it:
// wrap must be told what to do with the formatters of the sinks.
int main()
{
    const auto raw = std::make_shared<spdlog::logger>("x", std::make_shared<spdlog::sinks::null_sink_mt>());
#ifdef JSPDLOG_COMPILE_FAIL_CONTROL
    const auto logger = jspdlog::json_logger::wrap(raw, {});
#else
    const auto logger = jspdlog::json_logger::wrap(raw);
#endif
    logger.info("x");
}
