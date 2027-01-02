# Integrations

Use jspdlog with existing spdlog sinks and loggers, add trace IDs, or log values from a JSON library.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=3 --minlevel=2 -->

- [Working with spdlog](#working-with-spdlog)
  - [Using your own sinks](#using-your-own-sinks)
  - [Other spdlog loggers](#other-spdlog-loggers)
  - [Options belong to sinks](#options-belong-to-sinks)
  - [Sinks that write the raw message](#sinks-that-write-the-raw-message)
  - [Async logging](#async-logging)
  - [Registry](#registry)
  - [Compile-time settings](#compile-time-settings)
  - [spdlog v1 and v2](#spdlog-v1-and-v2)
- [Trace context](#trace-context)
- [JSON libraries](#json-libraries)

<!-- mdformat-toc end -->

## Working with spdlog

jspdlog replaces one part of spdlog, the formatter. Each sink of a `json_logger` gets a `json_formatter`, which writes
the whole line. The rest of spdlog works as you know it: its sinks, levels, `flush_on()`, error handlers, and on v1 the
registry, `dup_filter_sink` and `enable_backtrace()`. What breaks the output is anything that takes the formatter away:

- `set_pattern()` and `set_formatter()` on the logger or a sink, and on v1 also the global functions of that name for a
  registered logger
- a sink that was added later and has no `json_formatter`
- a sink that writes the raw message instead of the formatted line

In these cases the output shows the text that jspdlog passes through spdlog internally, which is not JSON.

### Using your own sinks

Pass a sink, a list of sinks or a range of them to the constructor:

```cpp
auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
    jspdlog::to_filename("app.log"), 10 * 1024 * 1024, 5);
jspdlog::json_logger logger("app", {console, file});
```

If you add a sink afterwards, for example with `sinks().push_back(...)` or `dist_sink::add_sink`, call
`jspdlog::install_json_formatter(*sink, options)` on the new sink. Set up sinks and error handlers before other
threads start logging.

Examples: [02_rotating_file.cpp](../example/02_rotating_file.cpp), [04_custom_sink.cpp](../example/04_custom_sink.cpp).

### Other spdlog loggers

Third-party libraries often log through spdlog's default logger. Install a formatter on it, and their lines are JSON
too:

```cpp
jspdlog::install_json_formatter(*spdlog::default_logger());   // spdlog v1
jspdlog::install_json_formatter(*spdlog::global_logger());    // spdlog v2
```

Whatever they log is escaped into the message field. The same happens if you log through `logger.spdlog_logger()` or
with the macros of spdlog, so you can mix them.

To add fields to a `spdlog::logger` that you already have, use `json_logger::wrap(logger, options)`. It installs a
formatter like the constructors do, and keeps the level and the error handler.

Example: [07_third_party.cpp](../example/07_third_party.cpp).

### Options belong to sinks

Each sink's formatter owns its options. If you construct a second `json_logger` on the same sink, it replaces the
formatter for both loggers, even if you leave the second logger's options at their defaults. Use `clone()` for a
second logger with the same sinks and output format:

```cpp
const auto db = logger.clone("db");
```

If each sink should have a schema of its own, set up the sinks first. Then wrap a logger with `keep_formatters`, which
installs nothing:

```cpp
#include <jspdlog/presets.h>

auto file = std::make_shared<spdlog::sinks::basic_file_sink_mt>(jspdlog::to_filename("app.ecs.json"));
auto console = std::make_shared<spdlog::sinks::stdout_sink_mt>();
jspdlog::install_json_formatter(*file, jspdlog::presets::ecs());
jspdlog::install_json_formatter(*console, jspdlog::presets::gcp());

auto db = jspdlog::json_logger::wrap(
    std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{file, console}), jspdlog::keep_formatters);
auto http = db.clone("http");
```

### Sinks that write the raw message

Most sinks write what the formatter gives them. These need attention:

| Sink                          | What to do                                       |
| ----------------------------- | ------------------------------------------------ |
| `syslog_sink`, `systemd_sink` | create them with `enable_formatting = true`      |
| `android_sink`                | keep the default `use_raw_msg = false`           |
| `ringbuffer_sink`             | use `last_formatted()`, not `last_raw()`         |
| `callback_sink`               | format in the callback, see below                |
| `mongo_sink`, `kafka_sink`    | not supported, they always store the raw message |

Your own sink should write what its `formatter_` returns, and not `msg.payload`. In a callback, use a `json_formatter`
that belongs to this sink alone, because it relies on the lock of the sink:

```cpp
auto formatter = std::make_shared<jspdlog::json_formatter>(options);
auto sink = std::make_shared<spdlog::sinks::callback_sink_mt>([formatter](const spdlog::details::log_msg &msg) {
    spdlog::memory_buf_t line;
    formatter->format(msg, line);
    send(std::string_view{line.data(), line.size()});
});
```

Do not send the raw message to anyone you do not trust. It contains the token by which jspdlog tells its own lines from
other text.

### Async logging

[`make_async_logger`](configuration.md#async-loggers) works the same on both versions of spdlog. If you build an async
logger yourself, they differ. In v2, async is a sink. In v1, it is a kind of logger, which you wrap:

```cpp
// spdlog v2
spdlog::sinks::async_sink::config cfg;
cfg.sinks = {std::make_shared<spdlog::sinks::stdout_color_sink_mt>()};
jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::async_sink>(cfg));

// spdlog v1
auto async = spdlog::create_async<spdlog::sinks::stdout_color_sink_mt>("app");
auto logger = jspdlog::json_logger::wrap(async, {}); // {}: the default options
```

An async logger of v1 does not keep its thread pool alive, so the pool has to outlive your logging.

Example: [05_async.cpp](../example/05_async.cpp).

### Registry

jspdlog registers nothing and changes no global state. With spdlog v1 you can register the `spdlog_logger()` of a
`json_logger` yourself, and then `get`, `drop`, `set_level`, `flush_on`, `flush_every`, `cfg::load_env_levels` and
`set_error_handler` work. `set_pattern`, `set_formatter` and `initialize_logger` replace the formatter. spdlog v2 has no
registry, only a global logger.

### Compile-time settings

| Setting                 | Effect on jspdlog                                                                  |
| ----------------------- | ---------------------------------------------------------------------------------- |
| `SPDLOG_LEVEL_NAMES`    | Changes the `level` values. The defaults are `trace` ... `warning` ... `critical`. |
| `SPDLOG_ACTIVE_LEVEL`   | None. It only removes the macros of spdlog.                                        |
| `JSPDLOG_ACTIVE_LEVEL`  | Removes the [level macros](guide.md#level-macros) below a level. Default: trace.   |
| `SPDLOG_NO_THREAD_ID`   | `thread` is always 0.                                                              |
| `SPDLOG_EOL`            | None. Set `json_options::eol`.                                                     |
| `SPDLOG_USE_STD_FORMAT` | Supported with spdlog v1 and C++20. `fmt::runtime` is not available then.          |
| `SPDLOG_NO_EXCEPTIONS`  | Not supported. The header stops with an `#error`.                                  |

With `SPDLOG_USE_STD_FORMAT`, `std::runtime_format` takes the place of `fmt::runtime`, if the standard library reports
`__cpp_lib_format` 202311L or newer.

The MDC of spdlog, its `%&` flag, is not written. Use [`with()`](guide.md#fields-and-child-loggers).

### spdlog v1 and v2

The same header supports both. `jspdlog::level` is the level type of either version, so `jspdlog::level::info` always
works. Where your own code touches spdlog, these differences matter:

| Area                | v1.x (1.12 or newer)                    | v2.x                       | With jspdlog                                   |
| ------------------- | --------------------------------------- | -------------------------- | ---------------------------------------------- |
| Level type          | `spdlog::level::level_enum`             | `enum class spdlog::level` | `jspdlog::level`                               |
| Async               | `async_logger` and a thread pool        | `async_sink`               | `make_async_logger`, or your own               |
| Async `discard_new` | not in 1.12                             | yes                        | `make_async_logger` throws where it is missing |
| File paths          | `std::string` (or `std::wstring`)       | `std::filesystem::path`    | factories take `std::filesystem::path`         |
| Default logger      | `spdlog::default_logger()`              | `spdlog::global_logger()`  | `install_json_formatter` on either             |
| Registry            | `register_logger`, `get`, `set_pattern` | removed                    | see [Registry](#registry)                      |
| Async worker errors | the logger's error handler              | `async_sink`'s own handler | `make_async_logger` installs both              |
| `std::format` mode  | `SPDLOG_USE_STD_FORMAT` with C++20      | none                       | supported                                      |

## Trace context

If your services use distributed tracing, bind the IDs of the trace to the logger of the request. You can then go from a
trace to its log lines. `jspdlog/trace.h` reads the W3C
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

The names follow OpenTelemetry. To rename them, pass `trace_keys` as the second argument. The
[presets](configuration.md#schema-presets) have functions of their own:

| Function                                  | Fields                                                                                                               |
| ----------------------------------------- | -------------------------------------------------------------------------------------------------------------------- |
| `trace_fields(ctx, keys)`                 | `trace_id`, `span_id`, `trace_flags`                                                                                 |
| `presets::ecs_trace_fields(ctx)`          | `trace.id`, `span.id`                                                                                                |
| `presets::gcp_trace_fields(ctx, project)` | `logging.googleapis.com/trace` (the bare id, or `projects/<project>/traces/<id>`), `.../spanId`, `.../trace_sampled` |
| `presets::datadog_trace_fields(ctx)`      | `trace_id`, `span_id`, the full 128-bit id in hex                                                                    |

A `trace_context` is a plain struct of bytes, so you can fill it from any tracing library. For the OpenTelemetry C++
SDK:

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

jspdlog needs no JSON library. If you use one, include its header, and its values become field values, also inside
containers and bound fields:

| Header                                                    | Values                                                                                    |
| --------------------------------------------------------- | ----------------------------------------------------------------------------------------- |
| [`jspdlog/nlohmann.h`](../include/jspdlog/nlohmann.h)     | any `nlohmann::basic_json`                                                                |
| [`jspdlog/rapidjson.h`](../include/jspdlog/rapidjson.h)   | `rapidjson::Value`, `rapidjson::Document`, and what `GetObject()` and `GetArray()` return |
| [`jspdlog/boost_json.h`](../include/jspdlog/boost_json.h) | `boost::json::value`, `object`, `array` and `string`                                      |
| [`jspdlog/glaze.h`](../include/jspdlog/glaze.h)           | `glz::generic`, and types that glaze reflects or that have `glz::meta`                    |

```cpp
#include <jspdlog/nlohmann.h>

logger.info({"items", items}, "loaded {} items", items.size());
// ...,"items":["alpha","beta"],"message":"loaded 2 items"}
```

Include the header in every source file that logs such values. RapidJSON values must be UTF-8.

The first three write the value piece by piece as jspdlog writes its own, so strings are escaped and checked. glaze
writes its text itself, and jspdlog only replaces invalid UTF-8 in it. Types that jspdlog already knows, such as
containers, enums and those with a `jspdlog_serialize`, keep jspdlog's form, except inside a type that glaze writes:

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

For any other library, or for JSON text that you already have, use `raw_json`:

```cpp
logger.info({"items", jspdlog::raw_json{items.dump()}}, "loaded {} items", items.size());
```

jspdlog does not check this text, so it has to be valid JSON in UTF-8. Line breaks in it become spaces, so that indented
JSON stays on one line.

Example: [06_nlohmann_raw_json.cpp](../example/06_nlohmann_raw_json.cpp).
