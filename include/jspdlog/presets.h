/**
 * @file
 * @brief Ready-made json_options for common log ingestion schemas.
 *
 * jspdlog::presets has one function each for Elastic Common Schema, Google Cloud Logging, Datadog and OpenTelemetry.
 * The function names are stable. The keys follow the current version of each schema, so a change in the keys that a
 * preset writes is a minor release with a CHANGELOG entry. The trace context functions for these schemas are in
 * jspdlog/trace.h.
 *
 * @copyright Copyright (c) 2026 Jan Moravec. Distributed under the MIT License, see LICENSE.
 */

#pragma once

#include <jspdlog/jspdlog.h>

#include <optional>

/**
 * @brief Ready-made json_options for the field names of common log ingestion schemas.
 *
 * A preset is a function that returns a filled json_options, so you can change any member afterwards. Every preset
 * leaves the call site off. Set source.enabled to write it, under the keys that each preset lists. The exception of an
 * exception call goes under the key that the schema uses, in an object with the schema's member names. Put schema
 * fields that do not change per call, such as ecs.version, into static_fields, which every preset leaves empty.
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
 * @brief Options for the Elastic Common Schema (ECS).
 *
 * The header fields are \@timestamp in UTC, log.logger, log.level, process.pid and process.thread.id. With
 * source.enabled set, the call site goes to log.origin.file.name, log.origin.file.line and log.origin.function.
 * Exceptions go under error, with type and message, which Elasticsearch expands to error.type and error.message.
 *
 * ECS requires ecs.version in every event. Set it in static_fields, because only you know which version your index
 * templates use.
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
 * @brief Options for the structured logs of Google Cloud Logging, which Cloud Run, GKE and the Ops Agent read from
 * stdout.
 *
 * The header fields are time, as an RFC 3339 string in UTC with nanoseconds, and severity. The logger, process and
 * thread fields stay as ordinary fields of the JSON payload.
 *
 * To write the call site where Cloud Logging looks for it, set source.enabled, and set source.key to
 * "logging.googleapis.com/sourceLocation". The file, line and function members already have the names that Cloud
 * Logging expects.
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
 * @brief Options for Datadog log attributes.
 *
 * The header fields are timestamp, as epoch milliseconds, logger.name, and status, which Datadog remaps to the log
 * level. Exceptions go under error, with kind and message. To write the call site, set source.enabled, and set
 * source.key to the name you want.
 *
 * The process and the thread are left out. Datadog's logger.thread_name holds a thread name, and jspdlog only has the
 * numeric thread ID. To write the ID anyway, set thread_key to a key of your own.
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
 * @brief Options for the OpenTelemetry log data model as flat JSON, for the filelog receiver of a collector.
 *
 * The header fields are timestamp in UTC with nanoseconds, logger, severity_text, severity_number, process.pid and
 * thread.id, and the message is body. With source.enabled set, the call site goes to code.file.path (the base name),
 * code.line.number and code.function.name. Exceptions go under exception, with type and message.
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
