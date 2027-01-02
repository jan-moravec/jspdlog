// The quick start of the README: log to the console, one JSON object per line.

#include <jspdlog/factories.h>

int main()
{
    const auto logger = jspdlog::make_stdout_logger("app");

    logger.info("hello {}", "world");
    logger.warn({"queue_depth", 42, "ok", true}, "slow path hit");

    // A child logger with bound fields. The parent does not change.
    const auto request = logger.with({"request_id", "abc-123"});
    request.info("request started");
}
