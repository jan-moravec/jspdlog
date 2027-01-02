#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/null_sink.h>

#include <stdexcept>

// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the valid line must compile. Without it:
// the fields of an exception call need a value for each key too.
int main()
{
    const jspdlog::json_logger logger("x", std::make_shared<spdlog::sinks::null_sink_mt>());
#ifdef JSPDLOG_COMPILE_FAIL_CONTROL
    logger.error(std::runtime_error("boom"), {"k", "v"}, "failed");
#else
    logger.error(std::runtime_error("boom"), {"k"}, "failed");
#endif
}
