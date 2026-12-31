#include <jspdlog/jspdlog.h>

#include <spdlog/sinks/null_sink.h>

#include <string>

// Built with JSPDLOG_COMPILE_FAIL_CONTROL, the valid line must compile. Without it:
// a call_fields variable refers to a temporary that is gone when the variable is used.
int main()
{
    const jspdlog::json_logger logger("x", std::make_shared<spdlog::sinks::null_sink_mt>());
#ifdef JSPDLOG_COMPILE_FAIL_CONTROL
    const jspdlog::fields fields{"user", std::string("ada")};
#else
    const jspdlog::call_fields fields{"user", std::string("ada")};
#endif
    logger.info(fields, "x");
}
