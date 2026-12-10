// A level below JSPDLOG_ACTIVE_LEVEL is removed, and a class derived from json_logger is checked against
// json_logger::log, not against a log member of its own.
#define JSPDLOG_ACTIVE_LEVEL 2 // SPDLOG_LEVEL_INFO: debug is removed

#include <jspdlog/jspdlog.h>
#include <jspdlog/macros.h>

#include <spdlog/sinks/null_sink.h>

struct derived_logger : jspdlog::json_logger
{
    using json_logger::json_logger;

    template <typename... Args>
    void log(jspdlog::level /*lvl*/, Args &&.../*args*/) const noexcept
    {
    }
};

// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the valid line must compile. Without it:
// a message must be a string, also for a derived logger whose own log accepts anything.
int main()
{
    const derived_logger logger("x", std::make_shared<spdlog::sinks::null_sink_mt>());
#ifdef JSPDLOG_COMPILE_FAIL_CONTROL
    JSPDLOG_DEBUG(logger, "x");
#else
    JSPDLOG_DEBUG(logger, 42);
#endif
}
