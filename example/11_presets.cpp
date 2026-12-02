// Schema presets and exceptions: the same events written with the field names of Elastic ECS and of OpenTelemetry, and
// an exception with its cause.

#include <jspdlog/jspdlog.h>
#include <jspdlog/presets.h>

#include <spdlog/sinks/stdout_sinks.h>

#include <exception>
#include <memory>
#include <stdexcept>

namespace
{

// Connecting fails, and the reason is the cause of the error.
void connect()
{
    try
    {
        throw std::runtime_error("connection refused");
    }
    catch (...)
    {
        std::throw_with_nested(std::runtime_error("cannot reach the database"));
    }
}

void log_failure(const jspdlog::json_logger &logger)
{
    try
    {
        connect();
    }
    catch (const std::exception &ex)
    {
        // The exception is written under the key of the schema, with its causes, after the fields of the line.
        logger.error(ex, {"host", "db1"}, "connect failed");
    }
}

} // namespace

int main()
{
    const auto sink = std::make_shared<spdlog::sinks::stdout_sink_mt>();

    // Elastic Common Schema. The presets leave the call site off; this also writes it, as log.origin.*.
    auto ecs = jspdlog::presets::ecs();
    ecs.source_key = "source";
    // Fields that belong to the deployment are written in every line of the sink, third-party lines included.
    ecs.static_fields = {"ecs.version", "8.11.0", "service.name", "orders"};
    const jspdlog::json_logger ecs_logger("app", sink, ecs);
    ecs_logger.info({"user", 42}, "order placed");
    log_failure(ecs_logger);

    // OpenTelemetry log data model, as read by a collector's filelog receiver.
    const jspdlog::json_logger otel_logger("app", sink, jspdlog::presets::otel());
    otel_logger.info({"user", 42}, "order placed");
    log_failure(otel_logger);
    return 0;
}
