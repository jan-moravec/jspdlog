# Integrations

How jspdlog works with the rest of spdlog, with tracing and with JSON libraries.

## Working with spdlog

jspdlog is a thin layer over spdlog. The `json_logger` constructors install a `json_formatter` on each sink. For an
existing `spdlog::logger`, use `json_logger::wrap`. With options it does the same, and with `jspdlog::keep_formatters`
it leaves the existing formatters alone. The formatter writes the whole line. Almost everything in spdlog still works:

| Safe                                                                       | Needs care                                               | Breaks the JSON output                             |
| -------------------------------------------------------------------------- | -------------------------------------------------------- | -------------------------------------------------- |
| any sink that formats lines: console, files, custom sinks from `base_sink` | sinks that write the raw message                         | `set_pattern()` or `set_formatter()` on the logger |
| levels, `flush_on()`, `flush()`, the error handler                         | sinks added later, and sinks shared with a plain logger  | the same globally on a registered logger (v1)      |
| async through `async_sink` (v2) or `wrap()` (v1)                           | `keep_formatters` on a sink that has no `json_formatter` |                                                    |
| logging through `spdlog_logger()` and spdlog's macros: the text is escaped | the lifetime of spdlog v1's async thread pool            |                                                    |
| v1 `enable_backtrace()`, `dup_filter_sink`, the v1 registry and `get()`    | `SPDLOG_LEVEL_NAMES`, which changes the `level` values   |                                                    |

[DESIGN.md](../DESIGN.md) explains how jspdlog works inside spdlog, and why.

### Other spdlog loggers

Loggers that jspdlog does not wrap can write JSON lines too. An example is spdlog's default logger, which third-party
libraries often use. Install a `json_formatter` on their sinks:

```cpp
jspdlog::install_json_formatter(*spdlog::default_logger());   // spdlog v1
jspdlog::install_json_formatter(*spdlog::global_logger());    // spdlog v2
```

Their message is escaped into the message field, so the line is valid JSON whatever they log. Do not call
`set_pattern()` on a sink of a `json_logger`, because it replaces the formatter. Example:
[07_third_party.cpp](../example/07_third_party.cpp).

### Options belong to sinks

Each sink has one `json_formatter`, and only the formatter applies `json_options`. So all lines of a sink follow the
same options, whoever logged them. The `json_logger` constructors take options only to install them on the logger's
sinks, and they replace the formatter that was there before. If you create two loggers on one sink, both write with the
options of the logger you created last, also when you gave it none. For a second logger with the same options, use
`logger.clone("name")`, which leaves the sinks alone.

To give each sink its own schema, set up the sinks once with `install_json_formatter`. Then wrap the loggers with
`keep_formatters`, which installs nothing:

```cpp
#include <jspdlog/presets.h>

auto file = std::make_shared<spdlog::sinks::basic_file_sink_mt>(jspdlog::to_filename("app.ecs.json"));
auto console = std::make_shared<spdlog::sinks::stdout_sink_mt>();
jspdlog::install_json_formatter(*file, jspdlog::presets::ecs());
jspdlog::install_json_formatter(*console, jspdlog::presets::gcp());

auto db = jspdlog::json_logger::wrap(
    std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{file, console}), jspdlog::keep_formatters);
auto http = db.clone("http");
// Each sink writes its own schema for both loggers, exceptions included.
```

With `keep_formatters`, a sink that has no `json_formatter` writes jspdlog's internal format, which is not JSON. `wrap`
has no default for its second argument, so you always choose.

### Sinks

Pass one sink, a list of sinks, or an iterator range. Sinks that write raw messages need special handling, described
below:

```cpp
auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
    jspdlog::to_filename("app.log"), 10 * 1024 * 1024, 5);
jspdlog::json_logger logger("app", {console, file});
```

- **Shared sinks.** Two json_loggers can share a sink. Each line carries the name of the logger that wrote it. The sink
  has only one formatter, so `clone()` the first logger, or [wrap](#options-belong-to-sinks) the loggers with
  `keep_formatters`.

- **Sinks shared with a plain spdlog logger, and sinks added later.** If you add a sink through
  `sinks().push_back(...)` or `dist_sink::add_sink`, call `install_json_formatter(*sink, options)` on it.

- **Custom sinks** should write the line that `formatter_` produces. `msg.payload` holds jspdlog's internal format, not
  JSON. Examples: [02_rotating_file.cpp](../example/02_rotating_file.cpp),
  [04_custom_sink.cpp](../example/04_custom_sink.cpp).

- **Sinks that write the raw message** instead of the formatted line show jspdlog's internal format:

  | Sink                          | What to do                                                        |
  | ----------------------------- | ----------------------------------------------------------------- |
  | `syslog_sink`, `systemd_sink` | Create them with `enable_formatting = true`.                      |
  | `android_sink`                | Keep the default `use_raw_msg = false`.                           |
  | `ringbuffer_sink`             | Use `last_formatted()`, not `last_raw()`.                         |
  | `callback_sink`               | Format in the callback with your own `json_formatter`, see below. |
  | `qt_sinks`                    | Safe; they call the formatter.                                    |
  | `mongo_sink`, `kafka_sink`    | Not supported; they always store the raw payload.                 |

  ```cpp
  auto formatter = std::make_shared<jspdlog::json_formatter>(options);
  auto sink = std::make_shared<spdlog::sinks::callback_sink_mt>([formatter](const spdlog::details::log_msg &msg) {
      spdlog::memory_buf_t line;
      formatter->format(msg, line);  // callback_sink_mt calls this under its mutex
      send(std::string_view{line.data(), line.size()});
  });
  ```

  Do not share one `json_formatter` between sinks, because it relies on the sink's mutex. Do not send the raw payload
  where untrusted parties can read it. It contains the token that tells jspdlog's lines apart from other text.

### Async logging

[`make_async_logger`](configuration.md#async-loggers) is the easy way. To build an async logger yourself, note that the two spdlog
versions differ. In spdlog v2, async is a sink. In spdlog v1, async is a logger type, so you `wrap` the logger, which
installs the formatter.

```cpp
// spdlog v2
spdlog::sinks::async_sink::config cfg;
cfg.sinks = {std::make_shared<spdlog::sinks::stdout_color_sink_mt>()};
jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::async_sink>(cfg));

// spdlog v1
auto async = spdlog::create_async<spdlog::sinks::stdout_color_sink_mt>("app");
auto logger = jspdlog::json_logger::wrap(async, {}); // {}: the default options
```

An spdlog v1 async logger holds only a weak reference to its thread pool. Keep the pool alive until you stop logging.
Example: [05_async.cpp](../example/05_async.cpp).

### Threads

Several threads can log through the same `json_logger`, its copies and its children. As in spdlog, use the `_mt` sinks.

### Registry and default logger

jspdlog never registers its loggers and never changes spdlog's global state. You can still register a json_logger's
`spdlog::logger` in the spdlog v1 registry. It is then safe with `get`, `drop`, `set_level`, `flush_on`, `flush_every`,
`cfg::load_env_levels` and `set_error_handler`. But `set_pattern`, `set_formatter` and `initialize_logger` replace the
formatter on its sinks. After `create_async`, call `wrap` with your options last. spdlog v2 has no registry, only a
global logger.

### Compile-time settings

| Setting                 | Effect on jspdlog                                                                  |
| ----------------------- | ---------------------------------------------------------------------------------- |
| `SPDLOG_LEVEL_NAMES`    | Changes the `level` values. The defaults are `trace` ... `warning` ... `critical`. |
| `SPDLOG_ACTIVE_LEVEL`   | No effect on jspdlog's calls and macros; it only strips spdlog's macros.           |
| `JSPDLOG_ACTIVE_LEVEL`  | jspdlog's own: removes the `JSPDLOG_*` macros below a level. Default: trace.       |
| `SPDLOG_NO_THREAD_ID`   | `thread` is always 0.                                                              |
| `SPDLOG_EOL`            | No effect on jspdlog's lines; set `json_options::eol`.                             |
| `SPDLOG_USE_STD_FORMAT` | Supported with spdlog v1 and C++20. `fmt::runtime` is not available then.          |
| `SPDLOG_NO_EXCEPTIONS`  | Not supported: the header stops with an `#error`. jspdlog needs C++ exceptions.    |

With `SPDLOG_USE_STD_FORMAT`, use `std::runtime_format` instead of `fmt::runtime`. It works only where the standard
library reports `__cpp_lib_format` 202311L or newer.

spdlog's MDC, the `%&` flag, is global thread-local state, and jspdlog does not write it. Use `with()` instead.

### spdlog v1 and v2

One header supports both versions. These differences affect your code:

| Area                | v1.x (1.12 or newer)                    | v2.x                       | With jspdlog                                         |
| ------------------- | --------------------------------------- | -------------------------- | ---------------------------------------------------- |
| Level type          | `spdlog::level::level_enum`             | `enum class spdlog::level` | `jspdlog::level::info` works for both                |
| Async               | `async_logger` and a thread pool        | `async_sink`               | `make_async_logger`, or your own with `wrap()` on v1 |
| Async `discard_new` | not in 1.12                             | yes                        | `make_async_logger` throws where it is missing       |
| File paths          | `std::string` (or `std::wstring`)       | `std::filesystem::path`    | factories take `std::filesystem::path`               |
| Default logger      | `spdlog::default_logger()`              | `spdlog::global_logger()`  | `install_json_formatter` on either                   |
| Registry            | `register_logger`, `get`, `set_pattern` | removed                    | see [Registry](#registry-and-default-logger)         |
| Async worker errors | the logger's error handler              | `async_sink`'s own handler | `make_async_logger` installs both                    |
| `std::format` mode  | `SPDLOG_USE_STD_FORMAT` with C++20      | none                       | supported                                            |

## Trace context

`jspdlog/trace.h` connects your logs to distributed traces. Bind the trace and span IDs of a request to a child logger,
and you can find every line of the request from its trace. jspdlog reads the W3C
[`traceparent`](https://www.w3.org/TR/trace-context/#traceparent-header) header itself and needs no tracing library:

```cpp
void handle(const jspdlog::json_logger &logger, const request &req)
{
    // Without a valid header the context is empty, and trace_fields binds nothing.
    const auto ctx = jspdlog::parse_traceparent(req.header("traceparent")).value_or(jspdlog::trace_context{});
    const auto log = logger.with(jspdlog::trace_fields(ctx));
    log.info("handling request");
    // {...,"trace_id":"4bf92f3577b34da6a3ce929d0e0e4736","span_id":"00f067aa0ba902b7","trace_flags":"01",...}
}
```

- `parse_traceparent` accepts version `00` exactly as the standard defines it. For a header of a later version, it
  reads the parts that version `00` defines, as the standard requires.
- A `trace_context` is a plain struct with `trace_id`, `span_id` and `trace_flags` as bytes. You can fill it from any
  tracing library.
- Each schema has its own function. All IDs are written as lowercase hex. A context that is not `valid()` adds no
  fields.

| Function                                  | Fields                                                                                                               |
| ----------------------------------------- | -------------------------------------------------------------------------------------------------------------------- |
| `trace_fields(ctx, keys)` (OpenTelemetry) | `trace_id`, `span_id`, `trace_flags`; `trace_keys` renames them                                                      |
| `presets::ecs_trace_fields(ctx)`          | `trace.id`, `span.id`                                                                                                |
| `presets::gcp_trace_fields(ctx, project)` | `logging.googleapis.com/trace` (the bare id, or `projects/<project>/traces/<id>`), `.../spanId`, `.../trace_sampled` |
| `presets::datadog_trace_fields(ctx)`      | `trace_id`, `span_id`, the full 128-bit id in hex                                                                    |

With the OpenTelemetry C++ SDK, convert its span context. jspdlog needs no OpenTelemetry header for this:

```cpp
jspdlog::trace_context from_otel(const opentelemetry::trace::SpanContext &sc)
{
    jspdlog::trace_context ctx;
    sc.trace_id().CopyBytesTo(ctx.trace_id);
    sc.span_id().CopyBytesTo(ctx.span_id);
    ctx.trace_flags = sc.trace_flags().flags();
    return ctx;
}

const auto log = logger.with(jspdlog::trace_fields(from_otel(span->GetContext())));
```

Example: [13_trace_context.cpp](../example/13_trace_context.cpp).

## JSON libraries

The core header does not depend on a JSON library. If you already have JSON text, pass it as `raw_json`. jspdlog does
not check it, neither as JSON nor as UTF-8.

```cpp
logger.info({"items", jspdlog::raw_json{items.dump()}}, "loaded {} items", items.size());
```

Each line break in the text becomes a space, so indented JSON such as `items.dump(2)` stays on one line.

**nlohmann/json.** With [`jspdlog/nlohmann.h`](../include/jspdlog/nlohmann.h), any `nlohmann::basic_json` works as a value,
also inside containers and bound fields. Include the header in every source file that logs such values. The header
writes the value part by part, as jspdlog writes its own values. Invalid UTF-8 in its strings is replaced, and a
discarded value is written as `null`.

```cpp
#include <jspdlog/nlohmann.h>

logger.info({"items", items}, "loaded {} items", items.size());
// ...,"items":["alpha","beta"],"message":"loaded 2 items"}
```

Example: [06_nlohmann_raw_json.cpp](../example/06_nlohmann_raw_json.cpp).

**RapidJSON.** With [`jspdlog/rapidjson.h`](../include/jspdlog/rapidjson.h), a `rapidjson::Value`, a `rapidjson::Document`
and the views that `GetObject()` and `GetArray()` return work as values. Only the UTF-8 encoding is supported. Members
keep their order, also when a name repeats.

```cpp
#include <jspdlog/rapidjson.h>

rapidjson::Document config;
config.Parse(text);
logger.info({"config", config}, "loaded");
```

**Boost.JSON.** With [`jspdlog/boost_json.h`](../include/jspdlog/boost_json.h), `boost::json::value`, `object`, `array` and
`string` work as values. The header needs only the headers of Boost.JSON 1.75 or newer.

```cpp
#include <jspdlog/boost_json.h>

const boost::json::value config = boost::json::parse(text);
logger.info({"config", config}, "loaded");
```

Both headers write the value part by part through `json_writer`. So the strings are escaped and checked as jspdlog's own
are, integers stay integers, and NaN and infinity are written as `null`.

**glaze.** With [`jspdlog/glaze.h`](../include/jspdlog/glaze.h), every type that glaze can reflect or that has `glz::meta`
works as a value, and so does `glz::generic`. The header needs C++23, as glaze does, and is tested with glaze 9.1. It
writes the value with `glz::write`, so it looks as glaze writes it, escapes control characters as `\u00XX` and
replaces invalid UTF-8 in that text. Types that jspdlog already writes, such as standard containers, enums or types
with a `jspdlog_serialize` function, keep jspdlog's form. An enum with `glz::meta` is still written by glaze when it
is a member of a type that glaze writes. A reflected aggregate that can be called without arguments stays a
[lazy value](guide.md#skipping-work-when-a-level-is-off), as it is without glaze.h.

```cpp
#include <jspdlog/glaze.h>

struct limits
{
    int soft = 10;
    int hard = 100;
};

logger.info({"limits", limits{}}, "loaded");
// ...,"limits":{"soft":10,"hard":100},"message":"loaded"}
```

Include each of these headers in every source file that logs the values of its library.
