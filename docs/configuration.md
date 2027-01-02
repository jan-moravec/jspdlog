# Configuration

Set the fields and names in your JSON output, then choose a logger for the console, a file or a worker thread.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=3 --minlevel=2 -->

- [Configuring the output](#configuring-the-output)
  - [Static fields](#static-fields)
  - [Schema presets](#schema-presets)
  - [Long lines](#long-lines)
- [Factories](#factories)
  - [Async loggers](#async-loggers)

<!-- mdformat-toc end -->

## Configuring the output

`jspdlog::json_options` describes the line. Change what you need and pass it to a factory or a constructor:

```cpp
jspdlog::json_options opts;
opts.timestamp.key = "ts";                                  // rename
opts.process_key = std::nullopt;                            // leave out
opts.timestamp.time_type = spdlog::pattern_time_type::utc;  // timestamps end in Z
const auto logger = jspdlog::make_stdout_logger("app", opts);
// {"ts":"2026-05-13T07:00:00.000Z","logger":"app","level":"info","thread":5678,"message":"hi"}
```

The options belong to the sink, not to the logger, which matters once
[two loggers share a sink](integrations.md#options-belong-to-sinks).

| Option                           | Default             | Meaning                                                   |
| -------------------------------- | ------------------- | --------------------------------------------------------- |
| `timestamp`                      | see below           | the timestamp                                             |
| `logger_key`, `level_key`        | `logger`, `level`   | header keys; `std::nullopt` leaves one out                |
| `severity_key`                   | off                 | a numeric severity after the level                        |
| `process_key`, `thread_key`      | `process`, `thread` | header keys; `std::nullopt` leaves one out                |
| `source`                         | off                 | the [call site](guide.md#call-sites), see below           |
| `message_key`                    | `message`           | the message                                               |
| `exception`                      | see below           | the exception of an [exception call](guide.md#exceptions) |
| `level_names`                    | spdlog's            | a `level_name_table` with the seven names, trace to off   |
| `severity_numbers`               | OpenTelemetry's     | trace 1, debug 5, info 9, warn 13, error 17, critical 21  |
| `eol`                            | `"\n"`              | the line ending, the same on every platform               |
| `static_fields`                  | none                | [fields of every line](#static-fields)                    |
| `max_line_size`, `truncated_key` | off, `truncated`    | see [Long lines](#long-lines)                             |
| `on_duplicate_key`               | none                | see [Duplicate keys](guide.md#duplicate-keys)             |

The header fields come in the order timestamp, logger, level, severity, process, thread and source.

Three of the options are groups. `timestamp` is a `timestamp_options`:

| Member      | Default          | Meaning                                                                                     |
| ----------- | ---------------- | ------------------------------------------------------------------------------------------- |
| `key`       | `timestamp`      | the key; `std::nullopt` leaves the timestamp out                                            |
| `format`    | `rfc3339_millis` | a `timestamp_format`: `rfc3339_millis`, `rfc3339_micros`, `rfc3339_nanos` or `epoch_millis` |
| `time_type` | local            | local time with its offset, or UTC ending in `Z`                                            |

The RFC 3339 formats write a string such as `"2026-11-23T08:00:00.123+01:00"`. `epoch_millis` writes a number such as
`1795417200123`, for which the time zone does not matter.

`source` is a `source_options`:

| Member                     | Default                    | Meaning                                                    |
| -------------------------- | -------------------------- | ---------------------------------------------------------- |
| `enabled`                  | `false`                    | write the call site, `{"file":..,"line":..,"function":..}` |
| `flat`                     | `false`                    | the call site as three fields of the line instead          |
| `key`                      | `source`                   | the key of the object; not used when `flat`                |
| `file`, `line`, `function` | `file`, `line`, `function` | the names of those three                                   |

And `exception` is an `exception_options`:

| Member                                         | Default                                        | Meaning                           |
| ---------------------------------------------- | ---------------------------------------------- | --------------------------------- |
| `key`                                          | `error`                                        | the key of the exception's object |
| `type`, `message`, `cause`, `code`, `category` | `type`, `message`, `cause`, `code`, `category` | the members of that object        |

The options are checked when a logger or a formatter is created with them. If two keys in one object are the same, or a
key has a quote, a backslash, a control character or invalid UTF-8, you get a `std::invalid_argument`.

### Static fields

`static_fields` are in every line that the sink writes, also in lines from loggers that jspdlog does not wrap. They are
for facts about the deployment, such as the service and its version. What belongs to one request goes into
[`with()`](guide.md#fields-and-child-loggers).

```cpp
#include <jspdlog/presets.h>

auto options = jspdlog::presets::ecs();
options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
const auto logger = jspdlog::make_stdout_logger("app", options);
// {"@timestamp":"...","log.logger":"app",...,"ecs.version":"8.11.0","service.name":"checkout","message":"..."}
```

### Schema presets

Log systems expect certain names. A preset from `jspdlog/presets.h` is a function that returns a filled `json_options`,
which you can still change.

| Preset               | Header fields                                                                                                                 | Call site                                                                   | Exception                      |
| -------------------- | ----------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------- | ------------------------------ |
| `presets::ecs()`     | `@timestamp` (UTC, ms), `log.logger`, `log.level`, `process.pid`, `process.thread.id`                                         | flat: `log.origin.file.name`, `log.origin.file.line`, `log.origin.function` | `error`: `type`, `message`     |
| `presets::gcp()`     | `time` (UTC, ns), `severity` (`DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL`), `logger`, `process`, `thread`                 | an object under `source` unless you change the key                          | `error`: `type`, `message`     |
| `presets::datadog()` | `timestamp` (epoch ms), `logger.name`, `status`                                                                               | an object under the `source.key` you choose                                 | `error`: `kind`, `message`     |
| `presets::otel()`    | `timestamp` (UTC, ns), `logger`, `severity_text` (`TRACE` ... `FATAL`), `severity_number`, `process.pid`, `thread.id`, `body` | flat: `code.file.path`, `code.line.number`, `code.function.name`            | `exception`: `type`, `message` |

To include the call site, set `source.enabled = true`. For Google Cloud Logging, also set `source.key` to
[`"logging.googleapis.com/sourceLocation"`](https://docs.cloud.google.com/logging/docs/structured-logging) so the
collector recognizes it.

Elastic's ECS requires the field `ecs.version`, which the preset cannot know, so set it in `static_fields` as above. For
OpenTelemetry, configure the `json_parser` of the collector to move `timestamp` and `severity_text` into place. The
Datadog preset leaves the thread out, because Datadog expects a thread name and jspdlog only has the number. If you want
the number anyway, set `thread_key`.

Example: [11_presets.cpp](../example/11_presets.cpp).

### Long lines

Check how large a record your log pipeline accepts before it splits or rejects the line. Set `max_line_size` below
that limit; jspdlog counts bytes without the line ending. For example, Docker's log copier has a
[16 KiB default buffer](https://github.com/moby/moby/blob/master/daemon/logger/copier.go) that a logging driver can
override. Leave room for the newline when sizing output for that default:

```cpp
auto options = jspdlog::presets::gcp();
options.max_line_size = 16 * 1024 - 1;  // Docker: 16 KiB including the line feed
```

When a line is too long, jspdlog keeps the header and static fields and adds `truncated` with the original byte
count. The remaining space goes to the message first, which is shortened if needed, then to the exception, the bound
fields and the fields of the call, in this order. Exceptions and fields are kept whole or left out:

```cpp
// a logger named app, with max_line_size = 80 and no timestamp, process or thread
logger.info({"a", 1, "big", std::string(200, 'x')}, "m");
// {"logger":"app","level":"info","truncated":260,"a":1,"message":"m"}
```

This is not a hard cap: if the header, static fields and truncation marker alone exceed the limit, jspdlog still
writes them.

## Factories

[`jspdlog/factories.h`](../include/jspdlog/factories.h) creates the common loggers in one call, and you do not need to
include a sink header of spdlog:

```cpp
#include <jspdlog/factories.h>

const auto console = jspdlog::make_stdout_logger("app");
const auto errors = jspdlog::make_stderr_logger("app");
const auto file = jspdlog::make_file_logger("app", "app.log");  // one file, appended to
const auto rotating = jspdlog::make_rotating_file_logger("app", "app.log");  // 10 MiB files, 5 old ones kept
const auto daily = jspdlog::make_daily_file_logger("app", "app.log", {2, 30});  // app_<date>.log, a new one at 02:30
```

The arguments are the name of the logger, the file and its settings, the `json_options`, and a `factory_options`. The
result is an ordinary `json_logger`. The sinks are the thread-safe ones of spdlog, without colors, and nothing is
registered with spdlog. Errors go to an [`error_handler`](errors-and-limits.md#the-json-error-handler) that writes to
stderr, unless you set another one in `factory_options::error_handler`.

The file factories have settings of their own:

| Struct             | Member            | Default | Meaning                                                     |
| ------------------ | ----------------- | ------- | ----------------------------------------------------------- |
| `file_options`     | `truncate`        | `false` | empty a file that exists, instead of appending to it        |
| `rotating_options` | `max_size`        | 10 MiB  | size in bytes at which the file is rotated; 0 is an error   |
|                    | `max_files`       | 5       | old files kept besides the current one                      |
|                    | `rotate_on_open`  | `false` | rotate a file that exists when the logger is created        |
| `daily_options`    | `rotation_hour`   | 0       | hour of the local time, 0 to 23, at which a new file begins |
|                    | `rotation_minute` | 0       | minute of that hour                                         |
|                    | `truncate`        | `false` | empty a file that exists, instead of appending to it        |
|                    | `max_files`       | 0       | files kept, with the current one; 0 keeps all               |

Only one process should write to a file. The file sinks of spdlog are safe for several threads, but when one process
rotates the file, the others do not know about it. Give each process its own file name, for example with the process ID
in it.

File names are `std::filesystem::path`, so strings and wide strings work too. If you create a file sink yourself,
`jspdlog::to_filename(path)` gives the form that your version of spdlog expects. On Windows, spdlog v1 uses narrow names
unless it was built with `SPDLOG_WCHAR_FILENAMES`, and a name that the ANSI code page cannot represent makes the factory
throw a `spdlog::spdlog_ex`. Set that macro through spdlog's CMake option or its `tweakme.h`. Defining it in your
project alone does not match a prebuilt spdlog.

Example: [12_factories.cpp](../example/12_factories.cpp).

### Async loggers

`make_async_logger` gives a logger its own worker thread. The logging call serializes the fields and message, then
queues them. The worker formats the JSON line and writes it to the sinks.

```cpp
auto sink =
    std::make_shared<spdlog::sinks::rotating_file_sink_mt>(jspdlog::to_filename("app.log"), 10 * 1024 * 1024, 5);
jspdlog::async_options async;
async.queue_size = 16384;
async.overflow = jspdlog::overflow_policy::overrun_oldest;
const auto logger = jspdlog::make_async_logger("app", {sink}, {}, async);
```

| `async_options` | Default | Meaning                                                                           |
| --------------- | ------- | --------------------------------------------------------------------------------- |
| `queue_size`    | 8192    | lines the queue holds, at least 1; spdlog v2 accepts at most 250000               |
| `overflow`      | `block` | what a call does when the queue is full: `block`, `overrun_oldest`, `discard_new` |
| `error_handler` | empty   | as in `factory_options`                                                           |

The worker lives as long as the last copy of the logger, counting its children, its clones and any pointer from
`spdlog_logger()`. When the last one goes away, the worker writes the lines that are still queued and stops. Let that
happen before `main` returns. With `overrun_oldest` or `discard_new`, lines can be lost while the queue is full.

`flush()` only queues a request and does not wait until the sinks have flushed. The worker is not part of spdlog's
global thread pool, so `spdlog::shutdown()` does not touch it. spdlog 1.12 has no `discard_new`, and `make_async_logger`
throws if you ask for it there.

You can also [build an async logger yourself](integrations.md#async-logging) from spdlog's parts.
