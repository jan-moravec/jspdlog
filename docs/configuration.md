# Configuration

How to choose what a line looks like, and where it goes.

## Configuring the output

`jspdlog::json_options` controls what a line looks like. You can rename or remove the header fields, add fields to
every line, and set the clock and the line ending:

```cpp
jspdlog::json_options opts;
opts.timestamp.key = "ts";                                  // rename
opts.process_key = std::nullopt;                            // remove
opts.timestamp.time_type = spdlog::pattern_time_type::utc;  // timestamps end in Z
const auto logger = jspdlog::make_stdout_logger("app", opts);
// {"ts":"2026-05-13T07:00:00.000Z","logger":"app","level":"info","thread":5678,"message":"hi"}
```

Options belong to a sink, not to a logger. If several loggers share a sink, see
[Options belong to sinks](integrations.md#options-belong-to-sinks).

| Option                           | Default             | Meaning                                                   |
| -------------------------------- | ------------------- | --------------------------------------------------------- |
| `timestamp`                      | see below           | the timestamp                                             |
| `logger_key`, `level_key`        | `logger`, `level`   | header keys; `std::nullopt` leaves one out                |
| `severity_key`                   | off                 | a numeric severity after the level                        |
| `process_key`, `thread_key`      | `process`, `thread` | header keys; `std::nullopt` leaves one out                |
| `source`                         | off                 | the [call site](guide.md#call-sites), below               |
| `message_key`                    | `message`           | the message                                               |
| `exception`                      | see below           | the exception of an [exception call](guide.md#exceptions) |
| `level_names`                    | spdlog's            | the seven level names, trace to off                       |
| `severity_numbers`               | OpenTelemetry's     | trace 1, debug 5, info 9, warn 13, error 17, critical 21  |
| `eol`                            | `"\n"`              | the line ending, the same on every platform               |
| `static_fields`                  | none                | fields written in every line, below                       |
| `max_line_size`, `truncated_key` | off, `truncated`    | see [Long lines](#long-lines)                             |
| `on_duplicate_key`               | none                | see [Duplicate keys](guide.md#duplicate-keys)             |

`timestamp` is a `timestamp_options`:

| Member      | Default          | Meaning                                                                                     |
| ----------- | ---------------- | ------------------------------------------------------------------------------------------- |
| `key`       | `timestamp`      | the key; `std::nullopt` leaves the timestamp out                                            |
| `format`    | `rfc3339_millis` | a `timestamp_format`: `rfc3339_millis`, `rfc3339_micros`, `rfc3339_nanos` or `epoch_millis` |
| `time_type` | local            | local time with its offset, or UTC ending in `Z`                                            |

`rfc3339_millis` writes a string such as `"2026-11-23T08:00:00.123+01:00"`. `epoch_millis` writes a number such as
`1795417200123`, and ignores `time_type`.

`source` is a `source_options`:

| Member                     | Default                    | Meaning                                                    |
| -------------------------- | -------------------------- | ---------------------------------------------------------- |
| `enabled`                  | `false`                    | write the call site, `{"file":..,"line":..,"function":..}` |
| `flat`                     | `false`                    | the call site as three fields of the line instead          |
| `key`                      | `source`                   | the key of the object; not used when `flat`                |
| `file`, `line`, `function` | `file`, `line`, `function` | the names of those three                                   |

`exception` is an `exception_options`:

| Member                     | Default                    | Meaning                              |
| -------------------------- | -------------------------- | ------------------------------------ |
| `key`                      | `error`                    | the key of the exception's object    |
| `type`, `message`, `cause` | `type`, `message`, `cause` | the members of that exception object |

The header fields always come in the order timestamp, logger, level, severity, process, thread and source.

The constructors, the factories and `install_json_formatter` check the options. They throw `std::invalid_argument` if a
key contains a quote, a backslash, a control character or invalid UTF-8, or if two keys in one object are the same.

### Static fields

`static_fields` are written in every line formatted with those options, including lines from loggers that jspdlog does
not wrap. Error reports include them when the report uses those options. Use them for facts about the deployment, such
as `service.name` or `ecs.version`. For request context, use [`with()`](guide.md#fields-and-child-loggers) instead.

```cpp
#include <jspdlog/presets.h>

auto options = jspdlog::presets::ecs();
options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
const auto logger = jspdlog::make_stdout_logger("app", options);
// {"@timestamp":"...","log.logger":"app",...,"ecs.version":"8.11.0","service.name":"checkout","message":"..."}
```

### Schema presets

Presets are in `jspdlog/presets.h`. A preset is a function that returns a filled `json_options`, which you can change
afterwards. Every preset leaves the call site off. Set `source.enabled` to write it.

| Preset               | Header fields                                                                                                                 | Call site                                                                   | Exception                      |
| -------------------- | ----------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------- | ------------------------------ |
| `presets::ecs()`     | `@timestamp` (UTC, ms), `log.logger`, `log.level`, `process.pid`, `process.thread.id`                                         | flat: `log.origin.file.name`, `log.origin.file.line`, `log.origin.function` | `error`: `type`, `message`     |
| `presets::gcp()`     | `time` (UTC, ns), `severity` (`DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL`), `logger`, `process`, `thread`                 | an object under `logging.googleapis.com/sourceLocation`, if you set it      | `error`: `type`, `message`     |
| `presets::datadog()` | `timestamp` (epoch ms), `logger.name`, `status`                                                                               | an object under the `source.key` you choose                                 | `error`: `kind`, `message`     |
| `presets::otel()`    | `timestamp` (UTC, ns), `logger`, `severity_text` (`TRACE` ... `FATAL`), `severity_number`, `process.pid`, `thread.id`, `body` | flat: `code.file.path`, `code.line.number`, `code.function.name`            | `exception`: `type`, `message` |

- **ECS** keys are flat and dotted, as ECS spells them. ECS requires `ecs.version`, which the preset cannot know. Set it
  in `static_fields`.
- **Google Cloud** has no `WARN` severity, so warnings are written as `WARNING`.
- **Datadog** expects a thread name in `logger.thread_name`, but jspdlog only has the numeric thread ID. So the preset
  leaves the thread out. To write the ID anyway, set `thread_key` to a key of your choice.
- **OpenTelemetry** names follow the log data model, in snake case. Configure the collector's `json_parser` to move
  `timestamp` and `severity_text` into place.

The field names were checked against each vendor's documentation on 2026-11-25. Example:
[11_presets.cpp](../example/11_presets.cpp).

### Long lines

Log pipelines split or reject long lines. Docker splits lines longer than 16 KiB, and journald splits at 48 KiB by
default. Cloud Logging rejects entries over 256 KB, and CloudWatch rejects entries over 1 MB. A split line is no longer
valid JSON. To avoid this, set `max_line_size` below your pipeline's limit. It counts bytes, without the line ending.

```cpp
auto options = jspdlog::presets::gcp();
options.max_line_size = 16 * 1024 - 1;  // Docker: 16 KiB including the line feed
```

A line that is too long keeps its header and static fields, and gets a `truncated` field with the size it would have
had. If these fields and the closing brace alone exceed the limit, the result exceeds it too. Otherwise, jspdlog adds
as much of the rest as fits, in this order:

1. the message, shortened at a character boundary if needed,
1. the exception, whole or not at all,
1. each field in turn, whole or not at all.

```cpp
// a logger named app, with max_line_size = 80 and no timestamp, process or thread
logger.info({"a", 1, "big", std::string(200, 'x')}, "m");
// {"logger":"app","level":"info","truncated":260,"a":1,"message":"m"}
```

## Line endings

By default, `\n` on every platform, even where spdlog's own lines end in
`\r\n`. To get CR LF, set `opts.eol = "\r\n"`.

## Factories

[`jspdlog/factories.h`](../include/jspdlog/factories.h) creates the most common loggers. You do not need to include any
spdlog sink header.

```cpp
#include <jspdlog/factories.h>

const auto console = jspdlog::make_stdout_logger("app");
const auto errors = jspdlog::make_stderr_logger("app");
const auto file = jspdlog::make_file_logger("app", "app.log");  // one file, appended to
const auto rotating = jspdlog::make_rotating_file_logger("app", "app.log");  // 10 MiB files, 5 old ones kept
const auto daily = jspdlog::make_daily_file_logger("app", "app.log", {2, 30});  // app_<date>.log, a new one at 02:30
```

Each factory takes the logger name, the arguments of its sink, then `json_options`, then its own settings. It returns
an ordinary `json_logger`. The sinks are spdlog's thread-safe sinks, without colors. Nothing is registered with spdlog.

| `factory_options` | Default | Meaning                                                                                                                           |
| ----------------- | ------- | --------------------------------------------------------------------------------------------------------------------------------- |
| `error_handler`   | empty   | Receives the logger's errors. Empty is an [`error_handler`](errors-and-limits.md#errors-and-the-error-handler) writing to stderr. |

| `file_options` | Default | Meaning                                                                 |
| -------------- | ------- | ----------------------------------------------------------------------- |
| `truncate`     | `false` | Empty a file that exists when it is opened, instead of appending to it. |

| `rotating_options` | Default | Meaning                                                                    |
| ------------------ | ------- | -------------------------------------------------------------------------- |
| `max_size`         | 10 MiB  | Bytes past which the file is rotated. spdlog throws for 0.                 |
| `max_files`        | 5       | Old files kept besides the current one.                                    |
| `rotate_on_open`   | `false` | Rotate a file that exists when the logger is made, so each run starts one. |

| `daily_options`   | Default | Meaning                                                                 |
| ----------------- | ------- | ----------------------------------------------------------------------- |
| `rotation_hour`   | 0       | Hour of the local time, 0 to 23, at which a new file begins.            |
| `rotation_minute` | 0       | Minute of that hour, 0 to 59.                                           |
| `truncate`        | `false` | Empty a file that exists when it is opened, instead of appending to it. |
| `max_files`       | 0       | Files kept, the current one included; 0 keeps all.                      |

The file factories take a `std::filesystem::path`, so a string, a wide string or a path all work. For a file sink that you
create yourself, `jspdlog::to_filename(path)` gives the form that your spdlog expects. On Windows with spdlog v1, names
are narrow unless spdlog is built with `SPDLOG_WCHAR_FILENAMES`. A name that the ANSI code page cannot represent then
makes the factory throw `spdlog::spdlog_ex`. Set the macro through spdlog's own CMake option or in its `tweakme.h`.
Defining it only in your own project does not match a prebuilt spdlog.

spdlog's file sinks are safe for several threads, but not for several processes. When one process rotates the file, the
others do not know about it. Let one process write each file, or give each process its own file name, for example with
the process id in it.

Example: [12_factories.cpp](../example/12_factories.cpp).

### Async loggers

`make_async_logger` takes a list of sinks and gives the logger its own worker thread. It works with both spdlog
versions. It does not use spdlog's global thread pool, and `spdlog::shutdown()` does not affect it.

```cpp
auto sink =
    std::make_shared<spdlog::sinks::rotating_file_sink_mt>(jspdlog::to_filename("app.log"), 10 * 1024 * 1024, 5);
jspdlog::async_options async;
async.queue_size = 16384;
async.overflow = jspdlog::overflow_policy::overrun_oldest;
const auto logger = jspdlog::make_async_logger("app", {sink}, {}, async);
```

| `async_options` | Default | Meaning                                                                              |
| --------------- | ------- | ------------------------------------------------------------------------------------ |
| `queue_size`    | 8192    | Lines the queue holds, at least 1. spdlog v2 accepts at most 250000.                 |
| `overflow`      | `block` | What a call does when the queue is full: `block`, `overrun_oldest` or `discard_new`. |
| `error_handler` | empty   | As in `factory_options`, which `async_options` extends.                              |

- The worker thread lives as long as the last copy of the logger, including children, clones and pointers returned by
  `spdlog_logger()`. When the last owner is destroyed, the remaining queued lines are processed and the thread is
  joined. Make sure this happens before `main` returns. An overflow policy can drop lines before shutdown.
- `flush()` enqueues a flush request rather than waiting for the sinks to flush. It may wait for queue space, and an
  overflow policy may drop the request.
- Fields are serialized on the calling thread. So references captured by a lazy value cannot dangle on the worker
  thread.
- spdlog 1.12 has no `discard_new`. There, `make_async_logger` throws if you ask for it.

To build an async logger yourself, see [Async logging](integrations.md#async-logging). Example: [05_async.cpp](../example/05_async.cpp).
