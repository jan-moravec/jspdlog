/**
 * @file
 * @brief Ready-made json_options for common log ingestion schemas.
 *
 * jspdlog::presets has one function per schema: Elastic Common Schema, Google Cloud Logging, Datadog and OpenTelemetry.
 * The function names are stable. The keys and values follow the current version of each schema, so a change of the keys
 * that a preset writes is a minor release with a CHANGELOG entry. jspdlog/trace.h has the presets for the keys of a
 * trace context.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <optional>

/**
 * @brief Ready-made json_options for the field names of common log ingestion schemas.
 *
 * A preset is a function that returns a filled json_options, so change any member afterwards. Each one leaves the call
 * site off: set source.enabled to write it, and see each preset for its keys. The exception of an exception call goes
 * under the key the schema uses for it, in an object with the member names of the schema. Put schema fields that are
 * not per call, such as ecs.version, into static_fields, which every preset leaves empty. jspdlog/trace.h gives the
 * trace context a form per schema too.
 *
 * @code
 * auto options = jspdlog::presets::ecs();
 * options.source.enabled = true; // also write the call site
 * jspdlog::json_logger logger("app", sink, options);
 * @endcode
 */
namespace jspdlog::presets
{

/**
 * @brief Elastic Common Schema: \@timestamp in UTC, log.level, log.logger, process.pid, process.thread.id, the call
 * site as log.origin.file.name, log.origin.file.line and log.origin.function, and exceptions under error with type and
 * message, which are error.type and error.message once Elasticsearch expands the dotted keys. ECS requires ecs.version
 * in every event; set it in static_fields, since only you know which version your index templates use. Set
 * source.enabled to write the call site.
 */
inline json_options ecs()
{
    json_options o;
    o.timestamp.key = "@timestamp";
    o.timestamp.time_type = spdlog::pattern_time_type::utc;
    o.level_key = "log.level";
    o.level_names = level_name_table{{"trace", "debug", "info", "warn", "error", "critical", "off"}};
    o.logger_key = "log.logger";
    o.process_key = "process.pid";
    o.thread_key = "process.thread.id";
    o.source.flat = true;
    o.source.file = "log.origin.file.name";
    o.source.line = "log.origin.file.line";
    o.source.function = "log.origin.function";
    return o;
}

/**
 * @brief Google Cloud Logging structured logs, as read from stdout by Cloud Run, GKE and the Ops Agent: severity, time
 * as an RFC 3339 string with nanoseconds in UTC, and the message. The logger, process and thread fields stay, as fields
 * of the JSON payload. The call site is off. To write it where Cloud Logging looks, set source.enabled and source.key =
 * "logging.googleapis.com/sourceLocation": the default key source is not where Cloud Logging looks, and the file, line
 * and function members already have the names of that field.
 */
inline json_options gcp()
{
    json_options o;
    o.timestamp.key = "time";
    o.timestamp.time_type = spdlog::pattern_time_type::utc;
    o.timestamp.format = timestamp_format::rfc3339_nanos;
    o.level_key = "severity";
    o.level_names = level_name_table{{"DEBUG", "DEBUG", "INFO", "WARNING", "ERROR", "CRITICAL", "DEFAULT"}};
    return o;
}

/**
 * @brief Datadog log attributes: the status that Datadog remaps, the date as epoch milliseconds, logger.name, and
 * exceptions under error with kind and message. To write the call site, set source.enabled, and source.key to the name
 * you want.
 *
 * The thread is left out: Datadog's logger.thread_name holds a name, and jspdlog has only the numeric id. Set
 * thread_key to write the id under a key of your own.
 */
inline json_options datadog()
{
    json_options o;
    o.timestamp.key = "timestamp";
    o.timestamp.format = timestamp_format::epoch_millis;
    o.level_key = "status";
    o.level_names = level_name_table{{"trace", "debug", "info", "warn", "error", "critical", "off"}};
    o.logger_key = "logger.name";
    o.thread_key = std::nullopt;
    o.process_key = std::nullopt;
    o.exception.type = "kind";
    return o;
}

/**
 * @brief The OpenTelemetry log data model as flat JSON, for a collector's filelog receiver: timestamp, severity_text,
 * severity_number and body, with the call site as code.file.path (the base name), code.line.number and
 * code.function.name, process.pid, thread.id and exceptions under exception with type and message. Set source.enabled
 * to write the call site.
 */
inline json_options otel()
{
    json_options o;
    o.timestamp.key = "timestamp";
    o.timestamp.time_type = spdlog::pattern_time_type::utc;
    o.timestamp.format = timestamp_format::rfc3339_nanos;
    o.level_key = "severity_text";
    o.level_names = level_name_table{{"TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", "OFF"}};
    o.severity_key = "severity_number";
    o.message_key = "body";
    o.logger_key = "logger";
    o.process_key = "process.pid";
    o.thread_key = "thread.id";
    o.source.flat = true;
    o.source.file = "code.file.path";
    o.source.line = "code.line.number";
    o.source.function = "code.function.name";
    o.exception.key = "exception";
    return o;
}

} // namespace jspdlog::presets
