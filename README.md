# jspdlog

[![CI](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml)
[![Coverage](https://codecov.io/gh/jan-moravec/jspdlog/branch/main/graph/badge.svg)](https://codecov.io/gh/jan-moravec/jspdlog)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows%20%7C%20macOS-blue)
[![License: MIT](https://img.shields.io/github/license/jan-moravec/jspdlog.svg)](LICENSE)

JSON-lines logging on top of [spdlog](https://github.com/gabime/spdlog), in a single C++17 header, with small optional
headers for [factories](#factories), [tests](#testing-your-logging), [trace context](#trace-context),
[level macros](#level-macros-and-skipping-work), [schema presets](#schema-presets), the
[error handler](#errors-and-the-error-handler) and [nlohmann/json](#json-libraries).

jspdlog wraps an `spdlog::logger` so that every call made through it writes one JSON object per line, with typed
fields that you add per call or bind to a child logger. You keep spdlog's sinks, levels and async support. It works
with spdlog **v1.x (1.12 or newer)** and **v2.x**, which spdlog has not released yet.

```json
{"timestamp":"2026-05-13T09:00:00.000+02:00","logger":"app","level":"info","process":1234,"thread":5678,"user_id":42,"message":"hello world"}
```

- **No macros required, no globals.** Loggers are plain objects that you create and pass around. Optional macros skip
  the arguments of a call whose level is off.
- **Typed fields.** Numbers and booleans stay numbers and booleans, so log tools can filter on them. Optionals, enums,
  durations, time points, containers and your own types have a JSON form too.
- **Context for inner code.** `with()` gives a child logger that adds fields to every line it writes.
- **Exceptions and schema presets.** `logger.error(ex, "...")` writes the exception with its causes, and one function
  call gives the field names of Elastic ECS, OpenTelemetry, Google Cloud Logging or Datadog.
- **Long lines** are cut to a size you set, so a log pipeline never splits one into invalid JSON.
- **Always valid JSON and valid UTF-8** for lines written through jspdlog: messages, keys, values and logger names are
  escaped, and invalid UTF-8 is replaced. Keys are unique unless you repeat one yourself: see
  [duplicate keys](#reserved-keys-and-duplicate-keys).

## Contents

**Basics:** [Quick start](#quick-start) · [Install](#install) · [Logging calls](#logging-calls) ·
[Fields and child loggers](#fields-and-child-loggers) · [Value types](#value-types) · [Exceptions](#exceptions) ·
[Configuring the line](#configuring-the-line) · [Factories](#factories) · [Testing your logging](#testing-your-logging)
· [Other spdlog loggers](#other-spdlog-loggers) · [FAQ](#faq)

**Advanced:** [How it works](#how-it-works) · [Options belong to sinks](#options-belong-to-sinks) ·
[Libraries and modules](#libraries-and-modules) · [Reserved keys and duplicate keys](#reserved-keys-and-duplicate-keys)
· [Call sites](#call-sites) · [Level macros and skipping work](#level-macros-and-skipping-work) ·
[Trace context](#trace-context) · [JSON libraries](#json-libraries) ·
[Errors and the error handler](#errors-and-the-error-handler) · [Working with spdlog](#working-with-spdlog) ·
[spdlog v1 and v2](#spdlog-v1-and-v2) · [Text encoding](#text-encoding) · [Design](#design) ·
[Guarantees and limits](#guarantees-and-limits) · [Versioning](#versioning) ·
[API at a glance](#api-at-a-glance)

## Basics

### Quick start

Fetch jspdlog with CMake (see [Install](#install) for the other ways), make a logger and log:

```cmake
include(FetchContent)
FetchContent_Declare(jspdlog GIT_REPOSITORY https://github.com/jan-moravec/jspdlog.git GIT_TAG v0.8.0)
FetchContent_MakeAvailable(jspdlog)
target_link_libraries(my_app PRIVATE jspdlog::jspdlog)
```

```cpp
#include <jspdlog/factories.h>

int main()
{
    const auto logger = jspdlog::make_stdout_logger("app");

    logger.info("hello {}", "world");
    logger.warn({"queue_depth", 42, "ok", true}, "slow path hit");

    // A child logger with bound fields. The parent is not changed.
    auto request = logger.with({"request_id", "abc-123"});
    request.info("request started");
}
```

```text
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"message":"hello world"}
{"timestamp":"...","logger":"app","level":"warning","process":...,"thread":...,"queue_depth":42,"ok":true,"message":"slow path hit"}
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"request_id":"abc-123","message":"request started"}
```

### Install

The library is one header, [include/jspdlog/jspdlog.h](include/jspdlog/jspdlog.h), and depends only on spdlog. The
optional headers next to it include it and add to it:

| Header                                                       | Adds                                                                | Needs besides the core header                  |
| ------------------------------------------------------------ | ------------------------------------------------------------------- | ---------------------------------------------- |
| [`jspdlog/factories.h`](include/jspdlog/factories.h)         | [Factories](#factories) for common loggers                          | spdlog's stdout, file and async parts          |
| [`jspdlog/macros.h`](include/jspdlog/macros.h)               | [Level macros](#level-macros-and-skipping-work)                     | nothing                                        |
| [`jspdlog/presets.h`](include/jspdlog/presets.h)             | [Schema presets](#schema-presets)                                   | nothing                                        |
| [`jspdlog/error_handler.h`](include/jspdlog/error_handler.h) | The [error handler](#errors-and-the-error-handler) that writes JSON | nothing                                        |
| [`jspdlog/testing.h`](include/jspdlog/testing.h)             | A sink that [keeps lines for tests](#testing-your-logging)          | spdlog's `base_sink`                           |
| [`jspdlog/trace.h`](include/jspdlog/trace.h)                 | W3C [trace context](#trace-context) as fields                       | nothing                                        |
| [`jspdlog/nlohmann.h`](include/jspdlog/nlohmann.h)           | `nlohmann::json` values as [field values](#json-libraries)          | nlohmann/json 3.10 or newer, which you provide |

Pick one:

- **CMake FetchContent**, as in the [Quick start](#quick-start).
- **add_subdirectory(extern/jspdlog)**, then link `jspdlog::jspdlog`.
- **find_package(jspdlog CONFIG REQUIRED)** after `cmake --install`.
- **vcpkg or Conan**, from a checkout of this repository, below.
- **Copy the directory** [include/jspdlog](include/jspdlog) into your project. On MSVC, compile with `/utf-8`, which
  {fmt} requires and the CMake target adds for you.

With CMake, jspdlog uses the spdlog of your project: an `spdlog::spdlog` target that you added before jspdlog, with
`add_subdirectory` or FetchContent, or else an installed spdlog of either major version that `find_package` finds.
Otherwise it fetches spdlog at `JSPDLOG_SPDLOG_GIT_TAG`, by default the latest v1 release.

spdlog v2 has no release yet. To use it, add it yourself or set `JSPDLOG_SPDLOG_GIT_TAG` to a commit of its `v2.x`
branch. CI tests `d24088deaa441a79267df8ae3dbc567fbe2a5e03`.

| CMake option             | Default        | Description                                                   |
| ------------------------ | -------------- | ------------------------------------------------------------- |
| `JSPDLOG_SPDLOG_GIT_TAG` | `v1.17.0`      | spdlog tag or commit to fetch when your project has none.     |
| `JSPDLOG_BUILD_TESTS`    | top-level only | Build the Catch2 tests.                                       |
| `JSPDLOG_BUILD_EXAMPLES` | top-level only | Build the programs in [example/](example).                    |
| `JSPDLOG_INSTALL`        | top-level only | Generate install rules for the headers and the CMake package. |

The options for fuzzing and benchmarks are in [CONTRIBUTING.md](CONTRIBUTING.md#build-options).

#### vcpkg and Conan

jspdlog is not in the vcpkg registry or in ConanCenter yet. This repository holds a vcpkg port and a Conan recipe, which
CI tests on Linux and Windows. Each uses its package manager's spdlog, which is v1, and gives you the target
`jspdlog::jspdlog` through `find_package(jspdlog CONFIG REQUIRED)`.

**vcpkg:** the [port](packaging/vcpkg/ports/jspdlog) downloads the release that its `vcpkg.json` names:

```sh
vcpkg install jspdlog --overlay-ports=packaging/vcpkg/ports
```

To build your checkout instead, see [CONTRIBUTING.md](CONTRIBUTING.md#vcpkg-port).

**Conan 2:** create the package in your local cache, then require `jspdlog/<version>` with the version that
[conanfile.py](conanfile.py) states. Your profile needs C++17 or newer.

```sh
conan create . --build=missing -s compiler.cppstd=17
```

### Logging calls

Each level (`trace`, `debug`, `info`, `warn`, `error`, `critical`) takes a message, fields or both, and
`log(level, ...)` takes the same with the level as data:

```cpp
logger.info("loaded {} items", n);    // a format string with arguments, checked at compile time
logger.info(text);                    // a std::string, std::string_view or const char* as the message
logger.info({"items", n});            // fields only, no message
logger.info({"items", n}, "loaded");  // fields and a message
logger.log(jspdlog::level::warn, "disk {}% full", pct);
```

- The message is always a JSON string. With arguments it is a format string, checked at compile time where the compiler
  can; `fmt::runtime(s)` passes one that is only known at run time.
- Without arguments a string is written as it is, braces included, as in spdlog: a literal, a `std::string`, a
  `std::string_view`, a `const char*` or a `char` buffer. Convert other string types first, as
  `info(fmt::to_string(buf))`.
- A single argument that is not a string, such as `info(42)`, does not compile. Values that keep their type belong in
  fields: `info({"value", 42})` writes `"value":42`.
- Each form also takes an [exception](#exceptions) first.

Logging calls are `noexcept`: see [errors](#errors-and-the-error-handler). Example: [01_console.cpp](example/01_console.cpp).

### Fields and child loggers

Fields are keys and values, usually a braced list in the call. A `jspdlog::fields` object holds the same, serialized
when it is built, for fields you reuse or bind:

```cpp
logger.info({"user_id", 42, "admin", false, "ratio", 0.25, "name", "ada"}, "login");
// ...,"user_id":42,"admin":false,"ratio":0.25,"name":"ada","message":"login"}

jspdlog::fields order{"order_id", 17, "currency", "EUR"};
order.insert("total", 12.5);
logger.info(order, "paid");
```

`with()` returns a child logger that adds fields to every line it writes. Inner code gets context without changing its
caller's logger:

```cpp
void handle(const jspdlog::json_logger &log, const request &req)
{
    const auto req_log = log.with({"request_id", req.id, "user_id", req.user});
    req_log.info("started");
    process(req_log, req);  // everything inside carries request_id and user_id
}
```

- Copies and children are cheap, because each holds two shared pointers. They share the `spdlog::logger`, so the level,
  sinks and error handler are shared, and `set_level` on a child changes its parent too. Use
  [`clone()`](#libraries-and-modules) for a level of its own. The bound fields are immutable, which makes logging
  through copies and children from several threads safe. The logging calls are `const`, so pass loggers as
  `const jspdlog::json_logger &`.
- A line reads: header, [static fields](#static-fields), fields of outer loggers, fields of inner loggers, fields of
  the call, the exception, message. Keys keep the order in which they were first inserted.
- `with()` merges: a key that an inner logger gives again replaces the outer value in its place. Fields of a call are
  appended as they are, so a call field that repeats a bound key, a key that a braced list repeats, or a key such as
  `message` or `level` that the line writes itself, appears twice. Avoiding that is up to you; debug builds report it.
  See [Reserved keys and duplicate keys](#reserved-keys-and-duplicate-keys).
- A braced list holds at most 16 pairs and is serialized only when the line is written, so a call at a disabled level
  serializes nothing. Build a `fields` object for more pairs.
- A key is written as it is given. A `fields` object, and so `with()` and `static_fields`, throws
  `std::invalid_argument` at once for a key with a quote, a backslash, a control character or invalid UTF-8. Put names
  that come from data into a map value, whose keys are escaped. A braced list cannot throw, so it escapes such a key.
- A default-constructed or moved-from `json_logger` is a null logger: it writes nothing and evaluates nothing, so a
  class can hold one as a member and assign it later. `if (log)` tells it apart.
- `clone(name)` gives a logger with a name and a level of its own on the same sinks, with the same bound fields.

Example: [03_fields.cpp](example/03_fields.cpp).

### Value types

Values keep their JSON type, however deeply they are nested, so `std::map<std::string, std::optional<std::vector<int>>>`
and `std::vector<jspdlog::fields>` are fine.

| C++ type                                                    | JSON                                                                     |
| ----------------------------------------------------------- | ------------------------------------------------------------------------ |
| `std::string`, `std::string_view`, `const char*`, `char`    | string (a null `const char*` is `null`)                                  |
| `bool`, integers, `std::byte`                               | `true` / `false`, number                                                 |
| `float`, `double`, `long double`                            | number; `2.0` keeps `.0`; NaN and Inf are `null`                         |
| `std::nullptr_t`, `std::monostate`                          | `null`                                                                   |
| `std::optional<T>`                                          | the value, or `null` when empty                                          |
| enums                                                       | the name if {fmt} has a formatter for the enum, otherwise the number     |
| `std::filesystem::path`                                     | UTF-8 string                                                             |
| `std::chrono::duration`                                     | milliseconds as a number                                                 |
| `std::chrono::system_clock::time_point`                     | RFC 3339 UTC string with milliseconds, `"2026-11-23T08:00:00.123Z"`      |
| ranges (`vector`, `array`, `span`, `list`, `set`, C arrays) | array                                                                    |
| maps whose key converts to `std::string_view`               | object, in the iteration order of the map                                |
| `std::pair`, `std::tuple`, maps with other keys             | array (`[key, value]` pairs for such maps)                               |
| `std::variant`                                              | the active alternative; `null` when valueless                            |
| `std::exception` and derived types, `std::exception_ptr`    | object with `type`, `message` and `cause`, see [Exceptions](#exceptions) |
| `jspdlog::fields`                                           | nested object                                                            |
| `jspdlog::raw_json{"..."}`                                  | inserted as is, not checked (an empty string is `null`)                  |
| your own types                                              | through `jspdlog_serialize` or `jspdlog::serializer`, below              |

- **Durations** with an integer count of whole milliseconds (`milliseconds`, `seconds`, ...) are integers; any other
  (`microseconds`, floating point) is a float that keeps `.0`, so the JSON type depends only on the C++ type. Put the
  unit in the key: `elapsed_ms`.
- **Time points** are UTC whatever the logger's time zone. Other clocks do not compile; convert to `system_clock`.
- **Enums** written as a name need a `fmt::formatter` or a `format_as`. `std::byte` is always a number.
- Wide characters and pointers other than `const char*` do not compile.

#### Your own types

Write a `jspdlog_serialize` function next to the type, in its namespace. It is found by argument-dependent lookup and
needs no JSON library:

```cpp
namespace shop
{
struct money { std::int64_t cents; std::string currency; };

inline void jspdlog_serialize(jspdlog::json_writer &w, const money &m)
{
    w.begin_object();
    w.member("cents", m.cents);
    w.member("currency", m.currency);
    w.end_object();
}
} // namespace shop

logger.info({"price", shop::money{1250, "EUR"}}, "checkout");
// ...,"price":{"cents":1250,"currency":"EUR"},"message":"checkout"}
```

For a type whose namespace you do not own, specialize `jspdlog::serializer`:

```cpp
template <>
struct jspdlog::serializer<QString>
{
    static void write(jspdlog::json_writer &w, const QString &s) { w.value(s.toStdString()); }
};
```

The writer inserts commas for you: in an object call `key` before each value, in an array `value` for each element;
`member(k, v)` is both. A serializer writes exactly one value, which release builds do not check. A serializer wins over
every built-in form except scalars. Example: [09_value_types.cpp](example/09_value_types.cpp).

#### Sensitive values

Wrap a value that must not appear in a log where you log it:

```cpp
logger.info({"email", jspdlog::redacted(email)}, "signed up");  // "email":"[redacted]"
logger.info({"card", jspdlog::masked(card, 4)}, "charged");      // "card":"************4242"
```

`redacted(v)` never looks at the value, of any type. `masked(text, keep_last)` writes every code point but the last
`keep_last` as `*`. Both hide what you wrap, not what a message or another field repeats; there is no redaction by key.

#### Bytes

A range is written element by element: `std::byte` and `unsigned char` as numbers, `char` as one-character strings. For
a contiguous range of `std::byte`, `unsigned char` or `char`, `as_hex(bytes)` writes lowercase hex and
`as_base64(bytes)` standard Base64 with padding:

```cpp
logger.debug({"frame", jspdlog::as_hex(bytes)});     // "frame":"0a1bff"
logger.debug({"frame", jspdlog::as_base64(bytes)});  // "frame":"Chv/"
```

`masked`, `as_hex` and `as_base64` refer to a variable they are given and move a temporary in. Inside a
[lazy value](#level-macros-and-skipping-work), return them around a temporary or a variable that outlives the call,
never around a local variable of the lambda:

```cpp
logger.debug({"frame", [&] { return jspdlog::as_hex(read_frame()); }});  // the bytes are moved in
logger.debug({"frame", [&] { auto f = read_frame(); return jspdlog::as_hex(f); }});  // wrong: f is gone
```

### Exceptions

Pass the exception first, followed by nothing, fields, a message, or fields and a message. It is written under
`error`, with its type, message and the nested causes that `std::throw_with_nested` adds, at most eight deep:

```cpp
try { db.connect(); }
catch (const std::exception &ex)
{
    logger.error(ex, {"host", host}, "connect failed");
}
// {...,"level":"error","host":"db1","error":{"type":"std::system_error","message":"Connection refused"},"message":"connect failed"}

try { run(); }
catch (...) { logger.error(std::current_exception(), {"job", id}, "job failed"); }
```

- The first argument is anything derived from `std::exception`, or a `std::exception_ptr`. A null pointer is written
  as `"error":null`, and an exception that is not a `std::exception` as `{"type":"unknown"}`.
- The exception goes after the fields of the line, just before the message. `json_options::exception`
  (see [Configuring the line](#configuring-the-line)) renames it and its members.
- The type name is the dynamic type, demangled, and the same on GCC, Clang and MSVC: `std::runtime_error`,
  `shop::payment_error`. Without RTTI it is `std::exception` and the causes are not inspected.
- It is written only when the line is, so a call at a disabled level computes nothing.
- An exception is also a field value, `{"cause", ex}`, written with the keys `type`, `message` and `cause` wherever it
  is.

Examples: [14_exception_ptr.cpp](example/14_exception_ptr.cpp), [11_presets.cpp](example/11_presets.cpp).

### Configuring the line

`jspdlog::json_options` renames or removes the header fields, adds fields to every line and sets the clock and line
ending:

```cpp
jspdlog::json_options opts;
opts.timestamp.key = "ts";                                  // rename
opts.process_key = std::nullopt;                            // remove
opts.timestamp.time_type = spdlog::pattern_time_type::utc;  // timestamps end in Z
const auto logger = jspdlog::make_stdout_logger("app", opts);
// {"ts":"2026-05-13T07:00:00.000Z","logger":"app","level":"info","thread":5678,"message":"hi"}
```

| Option                           | Default             | Meaning                                                  |
| -------------------------------- | ------------------- | -------------------------------------------------------- |
| `timestamp`                      | see below           | the timestamp                                            |
| `logger_key`, `level_key`        | `logger`, `level`   | header keys; `std::nullopt` leaves one out               |
| `severity_key`                   | off                 | a numeric severity after the level                       |
| `process_key`, `thread_key`      | `process`, `thread` | header keys; `std::nullopt` leaves one out               |
| `source`                         | off                 | the call site, below                                     |
| `message_key`                    | `message`           | the message                                              |
| `exception`                      | see below           | the exception of an [exception call](#exceptions)        |
| `level_names`                    | spdlog's            | the seven level names, trace to off                      |
| `severity_numbers`               | OpenTelemetry's     | trace 1, debug 5, info 9, warn 13, error 17, critical 21 |
| `eol`                            | `"\n"`              | the line ending, the same on every platform              |
| `static_fields`                  | none                | fields written in every line, below                      |
| `max_line_size`, `truncated_key` | off, `truncated`    | see [Long lines](#long-lines)                            |

`timestamp` is a `timestamp_options`:

| Member      | Default          | Meaning                                                                                     |
| ----------- | ---------------- | ------------------------------------------------------------------------------------------- |
| `key`       | `timestamp`      | the key; `std::nullopt` leaves the timestamp out                                            |
| `format`    | `rfc3339_millis` | a `timestamp_format`: `rfc3339_millis`, `rfc3339_micros`, `rfc3339_nanos` or `epoch_millis` |
| `time_type` | local            | local time with its offset, or UTC ending in `Z`                                            |

`rfc3339_millis` writes `"2026-11-23T08:00:00.123+01:00"`, and `epoch_millis` a number such as `1795417200123`, for
which `time_type` does not apply.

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

The header fields come in the order timestamp, logger, level, severity, process, thread, source. A key must be written
as it is given: one with a quote, a backslash, a control character or invalid UTF-8 is rejected, and so is a key used
twice in one object. The constructors, factories and `install_json_formatter` then throw `std::invalid_argument`.

#### Static fields

`static_fields` is written in every line of a sink, also by loggers jspdlog does not wrap and in error reports. Use it
for what belongs to the deployment, such as `service.name` or `ecs.version`; bind the context of a request with
[`with()`](#fields-and-child-loggers).

```cpp
#include <jspdlog/presets.h>

auto options = jspdlog::presets::ecs();
options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
const auto logger = jspdlog::make_stdout_logger("app", options);
// {"@timestamp":"...","log.logger":"app",...,"ecs.version":"8.11.0","service.name":"checkout","message":"..."}
```

#### Schema presets

`#include <jspdlog/presets.h>` for them. A preset is a function that returns a filled `json_options`; change any member
afterwards. The call site is off in every preset; set `source.enabled` to write it.

| Preset               | Header fields                                                                                                                 | Call site                                                                   | Exception                      |
| -------------------- | ----------------------------------------------------------------------------------------------------------------------------- | --------------------------------------------------------------------------- | ------------------------------ |
| `presets::ecs()`     | `@timestamp` (UTC, ms), `log.logger`, `log.level`, `process.pid`, `process.thread.id`                                         | flat: `log.origin.file.name`, `log.origin.file.line`, `log.origin.function` | `error`: `type`, `message`     |
| `presets::gcp()`     | `time` (UTC, ns), `severity` (`DEBUG`, `INFO`, `WARNING`, `ERROR`, `CRITICAL`), `logger`, `process`, `thread`                 | an object under `logging.googleapis.com/sourceLocation`, if you set it      | `error`: `type`, `message`     |
| `presets::datadog()` | `timestamp` (epoch ms), `logger.name`, `status`                                                                               | an object under the `source.key` you choose                                 | `error`: `kind`, `message`     |
| `presets::otel()`    | `timestamp` (UTC, ns), `logger`, `severity_text` (`TRACE` ... `FATAL`), `severity_number`, `process.pid`, `thread.id`, `body` | flat: `code.file.path`, `code.line.number`, `code.function.name`            | `exception`: `type`, `message` |

- **ECS** keys are flat and dotted, as ECS spells them. ECS requires `ecs.version`, which the preset cannot know: set it
  in `static_fields`.
- **Google Cloud** has no `WARN` severity, so warnings are `WARNING`.
- **Datadog**'s thread attribute, `logger.thread_name`, holds a name, and jspdlog has only the numeric thread id, so the
  preset leaves the thread out. Set `thread_key` to write the id under a key of your own.
- **OpenTelemetry** names are those of the log data model in snake case; configure the collector's `json_parser` to move
  `timestamp` and `severity_text` into place.

Field names were checked against each vendor's documentation on 2026-11-25. Example:
[11_presets.cpp](example/11_presets.cpp).

#### Long lines

Log pipelines split or reject long lines: Docker splits lines longer than 16 KiB, journald at 48 KiB by default, and
Cloud Logging and CloudWatch reject entries over 256 KB and 1 MB. A split line is not JSON. Set `max_line_size` below
the limit of yours, in bytes without the line ending:

```cpp
auto options = jspdlog::presets::gcp();
options.max_line_size = 16 * 1024 - 1;  // Docker: 16 KiB with the line feed
```

A longer line keeps its header and static fields, gets `"truncated":<size it would have had>`, and then keeps what
fits: the message first (cut at a character boundary), then the exception, then each field in order, each kept whole
or left out:

```cpp
// a logger named app, with max_line_size = 80 and no timestamp, process or thread
logger.info({"a", 1, "big", std::string(200, 'x')}, "m");
// {"logger":"app","level":"info","truncated":260,"a":1,"message":"m"}
```

### Factories

[`jspdlog/factories.h`](include/jspdlog/factories.h) makes the usual loggers without any spdlog sink header:

```cpp
#include <jspdlog/factories.h>

const auto console = jspdlog::make_stdout_logger("app");
const auto errors = jspdlog::make_stderr_logger("app");
const auto file = jspdlog::make_file_logger("app", "app.log");  // one file, appended to
const auto rotating = jspdlog::make_rotating_file_logger("app", "app.log");  // 10 MiB files, 5 old ones kept
const auto daily = jspdlog::make_daily_file_logger("app", "app.log", {2, 30});  // app_<date>.log, a new one at 02:30
```

Each takes the name, the arguments of its sink, then `json_options`, then its own settings, and returns an ordinary
`json_logger`. The sinks are spdlog's thread-safe ones, without colors. Nothing is registered with spdlog.

| `factory_options` | Default | Meaning                                                                                                       |
| ----------------- | ------- | ------------------------------------------------------------------------------------------------------------- |
| `error_handler`   | empty   | Receives the logger's errors. Empty is an [`error_handler`](#errors-and-the-error-handler) writing to stderr. |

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

`make_async_logger` takes the sinks and gives the logger a worker thread of its own. There is no global thread pool,
and `spdlog::shutdown()` does not affect it:

```cpp
auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>("app.log", 10 * 1024 * 1024, 5);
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

The worker lives as long as the last copy of the logger, children and clones included. When it goes away, the queued
lines are written and the thread is joined, so let that happen before `main` returns. `flush()` only queues a flush.
spdlog 1.12 has no `discard_new`, and `make_async_logger` throws for it there. Example:
[12_factories.cpp](example/12_factories.cpp).

### Testing your logging

[`jspdlog/testing.h`](include/jspdlog/testing.h) lets a test check what your code logs. `make_capture_logger` gives a
logger at level trace and a `capture_sink` that keeps every line in memory, without the line ending:

```cpp
#include <jspdlog/testing.h>

TEST_CASE("checkout logs the order id")
{
    auto [log, sink] = jspdlog::testing::make_capture_logger();
    checkout(log, order{42});
    CHECK(sink->last() == R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})");
}
```

- The default options, `testing::stable_options()`, leave out the timestamp, process and thread, which change from run
  to run, so a whole line can be compared. Pass other options, and a logger name, to `make_capture_logger`.
- `lines()` returns a copy of the lines, `last()` the newest one or an empty string, and `clear()` removes them, also
  while other threads log.
- The header does not parse lines. To check single members, parse the line with a JSON library.

Example: [15_testing.cpp](example/15_testing.cpp).

### Other spdlog loggers

Lines of loggers that jspdlog does not wrap, such as spdlog's default logger that third-party libraries use, become
JSON lines too once their sinks have a `json_formatter`:

```cpp
jspdlog::install_json_formatter(*spdlog::default_logger());   // spdlog v1
jspdlog::install_json_formatter(*spdlog::global_logger());    // spdlog v2
```

Their message is escaped into the message key, so the line stays valid JSON whatever they log. Do not call
`set_pattern()` on a sink of a `json_logger`: it replaces the formatter. More in
[Working with spdlog](#working-with-spdlog). Example: [07_third_party.cpp](example/07_third_party.cpp).

### FAQ

**Which line ending?** `\n` on every platform, as JSON Lines asks, also where spdlog's own lines end in `\r\n`. Set
`opts.eol = "\r\n"` for CR LF.

**Which C++ standard?** C++17 or newer. CI covers C++17 and C++20 with GCC, Clang, AppleClang and MSVC.

**How do I set the level from the environment?** Read the variable and pass it to `jspdlog::level_from_name`, which
takes `trace`, `debug`, `info`, `warn`, `warning`, `err`, `error`, `critical` and `off` in any case, on spdlog v1 and
v2. It returns an empty `std::optional` for anything else, so a typo keeps your default instead of turning logging off:

```cpp
const char *name = std::getenv("APP_LOG_LEVEL");
logger.set_level(jspdlog::level_from_name(name ? name : "").value_or(jspdlog::level::info));
```

**Why is a key written twice?** A field of the call repeats a bound key or another key of the call, or uses a key that
the line writes itself, such as `message`. jspdlog does not merge them on the line; debug builds report it. Rename the
field, or bind it with `with()`, which merges. See [Reserved keys and duplicate keys](#reserved-keys-and-duplicate-keys).

**Why is my line cut?** `max_line_size` is set, by you or in the options you were given, and the line was longer. See
[Long lines](#long-lines).

## Advanced

Most programs never need what follows. It explains how jspdlog works inside spdlog, and what libraries, wrappers and
unusual sinks have to know.

### How it works

```text
logger.info({"k", 1}, "hi")
  │  jspdlog writes a payload: token, version, sizes, the fields ,"k":1 and the escaped message "hi"
  ▼
spdlog::logger                   level check, error handling, async queue
  ▼
each sink's json_formatter       {"timestamp":...,"logger":"app","level":"info",...,"k":1,"message":"hi"}
                                  └── header fields, from the options ──┘ └── from the payload ──┘
```

When you create a `json_logger`, jspdlog installs a `json_formatter` on every sink of the `spdlog::logger`. The
formatter renders the whole line from spdlog's message. The payload is a random token, a version byte, two sizes, the
fields, the exception and the message, so the formatter can write the exception under the keys of its own options.

1. **The formatter lives on the sink, not on the logger.** Everything that shares a sink shares its formatter, and so
   its options.
1. **Every payload becomes valid JSON.** The formatter splits a payload that starts with its token into fields and
   message. Any other payload, from `spdlog_logger()->info(...)`, `SPDLOG_INFO`, third-party code or spdlog itself, is
   escaped into the message, so a crafted message can never add fields. A damaged payload ends up there too.

### Options belong to sinks

`json_options` describe the output of a sink, and only the sink's `json_formatter` applies them. A line follows one set
of options, header keys and exception keys alike, whoever logged it. The `json_logger` constructors take options only to
install them on the logger's sinks, replacing the formatter that was there. So two loggers created with different
options on one sink both write with the options of the last one.

To give each sink its own schema, set the sinks up once with `install_json_formatter` and wrap the loggers with
`json_logger::wrap`, which installs nothing:

```cpp
#include <jspdlog/presets.h>

auto file = std::make_shared<spdlog::sinks::basic_file_sink_mt>("app.ecs.json");
auto console = std::make_shared<spdlog::sinks::stdout_sink_mt>();
jspdlog::install_json_formatter(*file, jspdlog::presets::ecs());
jspdlog::install_json_formatter(*console, jspdlog::presets::gcp());

auto db = jspdlog::json_logger::wrap(std::make_shared<spdlog::logger>("db", spdlog::sinks_init_list{file, console}));
auto http =
    jspdlog::json_logger::wrap(std::make_shared<spdlog::logger>("http", spdlog::sinks_init_list{file, console}));
// Each sink writes its own schema for both loggers, exceptions included.
```

A sink of a wrapped logger that has no `json_formatter` writes jspdlog's payload text.

### Libraries and modules

A `json_formatter` takes fields only from payloads that carry its own random token. Each copy of the header has one
token, and whether the modules of a process (the executable and its shared libraries) share a copy depends on the
platform:

| Platform and build                                                           | One token for all modules             |
| ---------------------------------------------------------------------------- | ------------------------------------- |
| One executable with static libraries                                         | yes                                   |
| Linux and macOS shared libraries, default visibility                         | usually: the loader merges the static |
| Linux and macOS with `-fvisibility=hidden`, `-Bsymbolic` or a version script | no                                    |
| Windows DLLs                                                                 | no                                    |

The token travels inside a `json_logger`, so one rule makes every platform work:

> **The module that owns a sink creates the json_loggers and the error handlers for it. Other modules receive a
> `json_logger`, or `clone()` one. They never construct, `wrap()`, `install_json_formatter` or
> `error_handler` with a sink they do not own.**

```cpp
// works everywhere: the token travels inside the logger
void storage::init(const jspdlog::json_logger &app)
{
    log_ = app.clone("storage");          // its own name, same sinks, same token
    log_.set_level(jspdlog::level::warn);  // the app's logger keeps its level
}
```

`clone(name)` makes a new `spdlog::logger` with `spdlog::logger::clone`, which starts with the same level, flush level
and error handler, and keeps the logger it came from alive, with the worker of an asynchronous one.

| What a module does with a sink it does not own                 | What happens                                              |
| -------------------------------------------------------------- | --------------------------------------------------------- |
| `wrap()` and log                                               | Its lines have the fields inside the message              |
| construct or `install_json_formatter`                          | The owner's lines have the fields inside the message      |
| `error_handler` with that sink as `error_report_options::sink` | The sink's formatter escapes each report into the message |

Every such line is still valid JSON. A debug build reports a payload of another module's token, or of another jspdlog
version, through `JSPDLOG_ASSERT`; a release build writes it as described. All modules in a process should use the same
jspdlog version: the payload protocol is internal. Example: [16_libraries.cpp](example/16_libraries.cpp).

### Reserved keys and duplicate keys

A line has reserved keys: the enabled header keys, the call site key (or its three keys when `source.flat` is set),
the keys of the sink's static fields, the truncated key when `max_line_size` is set, the message key and, in a line
with the exception of an [exception call](#exceptions), the error key. A field with a reserved key writes the key
twice, and so does a field of a call that repeats a bound key or a key of the same call. The line is not merged,
because that would cost every line with fields of a call 9 to 36 percent; `with()` merges once, when the child is made.

Release builds write such a line as it is. Debug builds report it through `JSPDLOG_ASSERT` when the line is written,
against the keys of each sink that writes it. `JSPDLOG_ASSERT` defaults to `assert`.

There are two ways to check your keys:

- **In tests and at start-up.** `jspdlog::reserved_keys(options)` returns the keys a field must not have in a line of a
  sink with these options, in the order of the line. The error key is not in the list, because a field may use it in
  a line without an exception; check `options.exception.key` too for fields that go into exception calls.

  ```cpp
  for (const std::string &key : jspdlog::reserved_keys(options))
  {
      assert(!request_fields.contains(key));
  }
  ```

- **Every line, in every build.** Define a `JSPDLOG_ASSERT` that evaluates its condition in release builds too, the
  same way in every translation unit, before including jspdlog. It then compares every field of a line with every
  earlier one, for each sink, and checks what your serializers write:

  ```cpp
  void report_misuse(const char *what);  // your function; it must not log through the sink that writes the line

  #define JSPDLOG_ASSERT(cond, msg) ((cond) ? void() : report_misuse(msg))
  #include <jspdlog/jspdlog.h>
  ```

### Call sites

Every call records its file, line and function, with no macro. They are written when `source.enabled` is
set, as `"source":{"file":"main.cpp","line":12,"function":"handle"}`; the file is the base name and the function the
short name your compiler gives.

A function that logs on behalf of its caller would record its own line. Give it a `jspdlog::call_site` parameter that
defaults to `{}`, which records the place of the call, and pass it on with `at()`:

```cpp
void audit(const jspdlog::json_logger &log, std::string_view what, jspdlog::call_site where = {})
{
    log.at(where).info({"what", what}, "audit");  // the line of audit's caller
}
```

`at(where)` returns a `located_logger` with every call form, and the level macros take it in place of a logger:
`JSPDLOG_INFO(log.at(where), "audit")`. It holds a copy of the logger, so you may keep it. A call site from elsewhere
comes from `call_site::of(file, line, function)`, `call_site::of(spdlog::source_loc)` or, in C++20,
`call_site::of(std::source_location)`. The file and function pointers must stay valid until the line is written:
string literals and the compiler's names do. Example: [08_source_location.cpp](example/08_source_location.cpp).

A wrapper that takes a message with its format arguments uses `jspdlog::message_t<Args...>` as the message parameter.
The format string is checked at compile time as in a direct call, and the message records the wrapper's call site:

```cpp
template <typename... Args>
void audit(const jspdlog::json_logger &log, jspdlog::message_t<Args...> message, Args &&...args)
{
    log.warn({"audit", true}, message, std::forward<Args>(args)...);  // the line of audit's caller
}

audit(logger, "{} items removed", n);
```

### Level macros and skipping work

A call at a disabled level serializes nothing, but its arguments are evaluated first, as for any function. Three ways
skip that work:

- **Lazy values.** Pass a callable in a braced list; it runs only when the line is written, in the calling thread, so
  capturing by reference is safe, also with async logging. `fields` objects and `with()` do not take callables.

  ```cpp
  logger.debug({"id", q.id, "plan", [&] { return explain(q); }}, "planned");
  ```

- **`should_log(level)`**, before a block that only prepares logging.

- **Level macros.** `#include <jspdlog/macros.h>` for them: `JSPDLOG_TRACE`, `JSPDLOG_DEBUG`, `JSPDLOG_INFO`,
  `JSPDLOG_WARN`, `JSPDLOG_ERROR`, `JSPDLOG_CRITICAL` and `JSPDLOG_LOG(logger, level, ...)` take the same arguments as
  the member functions and evaluate nothing when the level is off, neither fields nor format arguments:

  ```cpp
  JSPDLOG_DEBUG(logger, {"plan", explain(q)}, "planned {}", describe(q));
  ```

The macros are also the only way to remove calls at compile time. Define `JSPDLOG_ACTIVE_LEVEL` to one of spdlog's
`SPDLOG_LEVEL_*` values, and the macros below it are removed:

```cmake
target_compile_definitions(app PRIVATE JSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)
```

A removed call is still type-checked. Only the macros read the setting, so translation units with different values
link together. It is independent of `SPDLOG_ACTIVE_LEVEL` and defaults to trace. Each macro is one
`do { } while (false)` statement, which clang-tidy's `cppcoreguidelines-avoid-do-while` reports unless its
`IgnoreMacros` option is set. With spdlog v1's `enable_backtrace()`, a call below the level is stored for
`dump_backtrace()`, so its arguments and lazy values run. Example: [10_lazy_values.cpp](example/10_lazy_values.cpp).

### Trace context

`#include <jspdlog/trace.h>`. Bind the trace and span id of a request to a child logger, and every line of the request
can be found from its trace. jspdlog reads the W3C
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

`parse_traceparent` accepts version `00` exactly as the standard writes it, and reads the version `00` parts of a header
of a later version, as the standard asks of a receiver. A `trace_context` is a plain struct
(`trace_id`, `span_id` and `trace_flags` as bytes), so you can fill it from any tracing library. Each schema has its
own function; all ids are lowercase hex, and a context that is not `valid()` gives no fields.

| Function                                  | Fields                                                                                                               |
| ----------------------------------------- | -------------------------------------------------------------------------------------------------------------------- |
| `trace_fields(ctx, keys)` (OpenTelemetry) | `trace_id`, `span_id`, `trace_flags`; `trace_keys` renames them                                                      |
| `presets::ecs_trace_fields(ctx)`          | `trace.id`, `span.id`                                                                                                |
| `presets::gcp_trace_fields(ctx, project)` | `logging.googleapis.com/trace` (the bare id, or `projects/<project>/traces/<id>`), `.../spanId`, `.../trace_sampled` |
| `presets::datadog_trace_fields(ctx)`      | `trace_id`, `span_id`, the full 128-bit id in hex                                                                    |

With the OpenTelemetry C++ SDK, convert its span context; jspdlog needs no header for it:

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

Example: [13_trace_context.cpp](example/13_trace_context.cpp).

### JSON libraries

The core header has no JSON library dependency. Serialize with yours and pass the text as `raw_json`, which is not
validated, neither as JSON nor as UTF-8:

```cpp
logger.info({"items", jspdlog::raw_json{items.dump()}}, "loaded {} items", items.size());
```

**nlohmann/json.** With [`jspdlog/nlohmann.h`](include/jspdlog/nlohmann.h), every `nlohmann::basic_json` is a value
like any other, also inside containers and bound fields. Include it in every translation unit that logs such values.
Invalid UTF-8 in its strings is replaced, and a discarded value is `null`.

```cpp
#include <jspdlog/nlohmann.h>

logger.info({"items", items}, "loaded {} items", items.size());
// ...,"items":["alpha","beta"],"message":"loaded 2 items"}
```

Example: [06_nlohmann_raw_json.cpp](example/06_nlohmann_raw_json.cpp).

**Glaze** needs no header of jspdlog's, only a serializer. This one, for glaze 9.1 and C++23, writes every type that
glaze can reflect or has `glz::meta` for; as with `raw_json`, the text is not checked:

```cpp
template <typename T>
struct jspdlog::serializer<T, std::enable_if_t<glz::reflectable<T> || glz::glaze_t<T>>>
{
    static void write(jspdlog::json_writer &w, const T &v) { w.raw(glz::write_json(v).value_or("null")); }
};
```

### Errors and the error handler

**Logging calls are `noexcept`,** and so are `flush()`, `flush_on()` and `set_level()`. That holds on spdlog v1 and v2,
so you can log in destructors, in `catch` blocks and while the stack unwinds. Constructors, `with()`, `clone()`,
`fields` and the factories may still throw.

| What fails                                                        | What happens                                               |
| ----------------------------------------------------------------- | ---------------------------------------------------------- |
| A serializer or lazy value                                        | The value is `"<jspdlog: serializer threw: what()>"`       |
| Writing the exception of a call                                   | Its type is `"<jspdlog: exception writer threw>"`          |
| Formatting the message                                            | The message is `"<jspdlog: message format threw: what()>"` |
| A sink, a flush, the async queue                                  | The error handler is called, and the line is dropped       |
| `std::bad_alloc` anywhere, or `std::length_error` for 4 GiB lines | The error handler is called, and the line is dropped       |

The limits of the guarantee:

- It does not cover the argument expressions of a call, such as `compute()` in `info("{}", compute())` or a temporary
  `fields` object, which run before the call. In a destructor, log with a braced list, and do not build a `fields`
  object or call `with()` there.
- A key type whose conversion to `std::string_view` throws ends the program.
- A `pthread_cancel` that takes effect inside a logging call ends the process.
- On an async logger of spdlog v1, a sink that throws something other than a `std::exception` ends the program: it
  leaves spdlog's worker thread. So does a handler that throws, unless a factory installed it.

spdlog's default handler prints plain text such as `[*** LOG ERROR ***] ...` to stderr. `jspdlog::error_handler` writes
JSON instead, and counts the errors. The [factories](#factories) install one; for a logger you make yourself:

```cpp
#include <jspdlog/error_handler.h>

const jspdlog::error_handler errors(logger.name());
logger.spdlog_logger()->set_error_handler(errors);
// {"timestamp":"...","logger":"app","level":"error","dropped":3,"message":"Failed writing to file ..."}
if (errors.error_count() > 0) { /* ... */ }
```

- It writes each error as one JSON line to stderr, or to another stream or sink through `error_report_options`. It
  never logs through spdlog, so a failing sink cannot recurse, or deadlock spdlog v2's error mutex.
- Reports closer together than `min_interval` (one second) are counted, and the next carries the number as `dropped`,
  which `dropped_key` renames. `format` holds the options of a line written to a stream; a report sink uses those of
  its own formatter, and must not be one of the failing logger's sinks.
- `error_count()` is the number of times the handler was called, reports that were not written included. With
  `stream = nullptr` it is a silent counter. Copies share the count, and one handler may serve several loggers. Lines
  dropped by an async overflow policy and placeholders are not counted, so 0 does not mean that nothing was lost.
- spdlog v1 calls the handler twice for a sink that throws something other than a `std::exception`, and for a handler
  that throws while it handles a sink error. It then skips the remaining sinks and the flush of that line.
- The handler belongs to the `spdlog::logger`, so it applies to every copy and child. With spdlog v2 async, errors on
  the worker thread go to the `async_sink`'s own handler, `async_sink::config::custom_err_handler`.

Any handler of your own must not throw, and must not log through the logger it serves: spdlog v2 calls it while holding
a mutex. A factory takes it in `factory_options::error_handler`, and discards what it throws. To silence reports:

```cpp
jspdlog::factory_options factory;
factory.error_handler = [](const std::string &) {};
```

Example: [17_error_handler.cpp](example/17_error_handler.cpp).

### Working with spdlog

jspdlog is a thin layer, and almost all of spdlog stays available.

| Safe                                                                       | Needs care                                              | Breaks the JSON output                             |
| -------------------------------------------------------------------------- | ------------------------------------------------------- | -------------------------------------------------- |
| any sink that formats lines: console, files, custom sinks from `base_sink` | sinks that write the raw message                        | `set_pattern()` or `set_formatter()` on the logger |
| levels, `flush_on()`, `flush()`, the error handler                         | sinks added later, and sinks shared with a plain logger | the same globally on a registered logger (v1)      |
| async through `async_sink` (v2) or `wrap()` (v1)                           | `wrap` on a sink that has no `json_formatter`           |                                                    |
| logging through `spdlog_logger()` and spdlog's macros: the text is escaped | the lifetime of spdlog v1's async thread pool           |                                                    |
| v1 `enable_backtrace()`, `dup_filter_sink`, the v1 registry and `get()`    | `SPDLOG_LEVEL_NAMES`, which changes the `level` values  |                                                    |

#### Sinks

Any spdlog sink works. Pass one sink, a list, or an iterator range:

```cpp
auto console = std::make_shared<spdlog::sinks::stdout_color_sink_mt>();
auto file = std::make_shared<spdlog::sinks::rotating_file_sink_mt>("app.log", 10 * 1024 * 1024, 5);
jspdlog::json_logger logger("app", {console, file});
```

- **Shared sinks.** Two json_loggers can share a sink; each line carries the name of the logger that wrote it. The sink
  has one formatter, so use one set of options per sink, or [wrap](#options-belong-to-sinks) the loggers.

- **Sinks shared with a plain spdlog logger, and sinks added later** through `sinks().push_back(...)` or
  `dist_sink::add_sink`: call `install_json_formatter(*sink, options)` on them.

- **Custom sinks** render the line with `formatter_`. `msg.payload` holds jspdlog's payload, not JSON. Examples:
  [02_rotating_file.cpp](example/02_rotating_file.cpp), [04_custom_sink.cpp](example/04_custom_sink.cpp).

- **Sinks that write the raw message** instead of the formatted line see jspdlog's payload:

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

  Don't share one `json_formatter` between sinks: it relies on the sink's mutex. Don't send the raw payload to a place
  that untrusted parties can read, because the token is then visible.

#### Async logging

[`make_async_logger`](#factories) works with both spdlog versions and owns its worker. To build it yourself: spdlog v2
makes async a sink; spdlog v1 makes it a logger type: install the formatter on it with
`install_json_formatter`, then `wrap` it:

```cpp
// spdlog v2
spdlog::sinks::async_sink::config cfg;
cfg.sinks = {std::make_shared<spdlog::sinks::stdout_color_sink_mt>()};
jspdlog::json_logger logger("app", std::make_shared<spdlog::sinks::async_sink>(cfg));

// spdlog v1
auto async = spdlog::create_async<spdlog::sinks::stdout_color_sink_mt>("app");
jspdlog::install_json_formatter(*async);
auto logger = jspdlog::json_logger::wrap(async);
```

Fields are serialized on the calling thread, so nothing captured by reference can dangle on the worker thread. A
spdlog v1 async logger holds only a weak reference to its thread pool: keep the pool alive until you stop logging.
Example: [05_async.cpp](example/05_async.cpp).

#### Threads

Several threads can log through the same `json_logger`, its copies and children. As in spdlog, use the `_mt` sinks.

#### Registry and default logger

jspdlog never registers its loggers and never touches spdlog's global state. In the spdlog v1 registry, a registered
json_logger's `spdlog::logger` is safe with `get`, `drop`, `set_level`, `flush_on`, `flush_every`,
`cfg::load_env_levels` and `set_error_handler`. `set_pattern`, `set_formatter` and `initialize_logger` replace the
formatter on its sinks; after `create_async`, call `install_json_formatter` last, then `wrap`. spdlog v2 has no
registry, only a global logger.

#### Compile-time settings

| Setting                 | Effect on jspdlog                                                                  |
| ----------------------- | ---------------------------------------------------------------------------------- |
| `SPDLOG_LEVEL_NAMES`    | Changes the `level` values. The defaults are `trace` ... `warning` ... `critical`. |
| `SPDLOG_ACTIVE_LEVEL`   | No effect on jspdlog's calls and macros; it only strips spdlog's macros.           |
| `JSPDLOG_ACTIVE_LEVEL`  | jspdlog's own: removes the `JSPDLOG_*` macros below a level. Default: trace.       |
| `SPDLOG_NO_THREAD_ID`   | `thread` is always 0.                                                              |
| `SPDLOG_EOL`            | No effect on jspdlog's lines; set `json_options::eol`.                             |
| `SPDLOG_USE_STD_FORMAT` | Supported with spdlog v1 and C++20. `fmt::runtime` is not available then.          |
| `SPDLOG_NO_EXCEPTIONS`  | Not supported: the header stops with an `#error`. jspdlog needs C++ exceptions.    |

spdlog's MDC (the `%&` flag) is thread-local global state and is not in jspdlog's lines. Use `with()` instead.

### spdlog v1 and v2

One header supports both; these are the differences you act on.

| Area                | v1.x (1.12 or newer)                    | v2.x                       | With jspdlog                                         |
| ------------------- | --------------------------------------- | -------------------------- | ---------------------------------------------------- |
| Level type          | `spdlog::level::level_enum`             | `enum class spdlog::level` | `jspdlog::level::info` works for both                |
| Async               | `async_logger` and a thread pool        | `async_sink`               | `make_async_logger`, or your own with `wrap()` on v1 |
| Async `discard_new` | not in 1.12                             | yes                        | `make_async_logger` throws where it is missing       |
| File paths          | `std::string` (or `std::wstring`)       | `std::filesystem::path`    | factories take `spdlog::filename_t`                  |
| Default logger      | `spdlog::default_logger()`              | `spdlog::global_logger()`  | `install_json_formatter` on either                   |
| Registry            | `register_logger`, `get`, `set_pattern` | removed                    | see [Registry](#registry-and-default-logger)         |
| Async worker errors | the logger's error handler              | `async_sink`'s own handler | `make_async_logger` installs both                    |
| `std::format` mode  | `SPDLOG_USE_STD_FORMAT` with C++20      | none                       | supported                                            |

### Text encoding

Every string jspdlog writes is valid UTF-8: keys, string values, messages, logger names, level names, file and
function names, and the text of a message logged directly on the `spdlog::logger`. Invalid bytes are replaced by one
U+FFFD for each maximal invalid subsequence, as the Unicode standard recommends; there is no setting, because a line
must always be valid JSON. To keep bytes that are not text, encode them, for example with [`as_base64`](#bytes).
U+2028 and U+2029 are written as they are; JSON allows them. `raw_json` is not checked.

### Design

jspdlog is structured JSON logging for C++ with explicit, composable context, built on spdlog's sinks. Go's `slog`,
zerolog and Serilog work this way; among C++ libraries, the others are macro-first, global, text-only, or pass context
through thread-local state. spdlog provides the sinks, and jspdlog adds the JSON encoding and the context model.

Principles:

1. **No macros required.** Every feature, the call site included, works through ordinary function calls.
1. **No global state.** jspdlog never uses spdlog's registry, default logger or global thread pool. Everything hangs off
   a logger object that the application owns. The payload token is chosen at random once per run and never changes;
   jspdlog has no global setting.
1. **Context is explicit.** Inner code receives a logger and derives a child with more fields.
1. **Every line is valid JSON**, whatever is passed in, including messages that bypass jspdlog.
1. **Nothing happens when a level is off.** Level checks come before any formatting or serialization.
1. **One core header, spdlog v1 and v2, C++17.** What needs more goes into an optional header.
1. **No JSON library dependency.** `raw_json` and serializers are the bridge to one.

Not goals: a sink or backend of its own, thread-local or global context (MDC), a logger registry, parsing JSON or
validating `raw_json`, and pretty-printed or multi-line output.

- **Why no thread-local context (MDC)?** It is hidden global state that breaks across threads and coroutines; pass a
  logger or a child.
- **Why one token per module?** A crafted string must never add fields; see [Libraries and modules](#libraries-and-modules).
- **Why do options belong to the sink?** One line follows one schema, whoever logged it.
- **Why are duplicate keys not merged on the line?** The merge cost 9 to 36 percent of a line; `with()` merges once.
- **Why is invalid UTF-8 replaced, with no setting?** A line must always be valid JSON.

### Guarantees and limits

Every line written by a `json_formatter` is one valid JSON object and valid UTF-8, whoever logged it, as long as
`raw_json` contents are valid JSON and UTF-8. With [`max_line_size`](#long-lines), every line is at most that long,
unless the header and static fields alone, with the truncated size, are longer. These can still produce invalid or
surprising output:

- sinks that write the raw message, and `set_pattern()` or `set_formatter()` on a sink (see
  [Working with spdlog](#working-with-spdlog));
- duplicate keys: fields with a [reserved key](#reserved-keys-and-duplicate-keys) of a sink, and fields of a call that
  repeat a bound key or another key of the call. Release builds do not check this;
- bytes that are not valid UTF-8 in `raw_json`, which is never checked;
- two different invalid keys that are replaced by the same text and written by a serializer, a map or a braced list;
- a serializer that writes more or less than one value: release builds do not check;
- a discarded nlohmann/json value nested inside another one;
- time points and timestamps outside the years 0000 to 9999, which are `null`, and a `long double` beyond the range of
  `double`, which many parsers cannot read;
- a sink shared by modules with their own copy of the header: the line stays valid JSON, but the fields appear inside
  the message (see [Libraries and modules](#libraries-and-modules)).

Option keys are written as they are given, never changed by escaping: one that would be is rejected when a formatter
is created.

### Versioning

From 1.0, [semantic versioning](https://semver.org/) covers:

- the C++ API in namespace `jspdlog` outside `detail`, [lazy values](#level-macros-and-skipping-work) in a braced list
  included;
- the public macros: `JSPDLOG_VERSION*`, `JSPDLOG_SPDLOG_V2`, `JSPDLOG_ASSERT` and those of `jspdlog/macros.h`;
- the JSON of a line written with default options: its key names and their order.

It does not cover `detail`, the `JSPDLOG_DETAIL_*` macros or the payload protocol between `json_logger` and
`json_formatter`. The names of the [preset](#schema-presets) functions are stable; the keys they write follow the
current version of each schema, and a change of keys is a minor release with a CHANGELOG entry.

### API at a glance

The full reference is the comments in the headers, written in Doxygen notation. No generated documentation is
published. Everything is in namespace `jspdlog`.

| Name                                                                                                                  | Header            | Purpose                                                          | See                                                 |
| --------------------------------------------------------------------------------------------------------------------- | ----------------- | ---------------------------------------------------------------- | --------------------------------------------------- |
| `json_logger`                                                                                                         | `jspdlog.h`       | The logger: levels, `log`, `with`, `clone`, `at`                 | [Logging calls](#logging-calls)                     |
| `json_logger::wrap`                                                                                                   | `jspdlog.h`       | Wrap an existing `spdlog::logger`                                | [Options belong to sinks](#options-belong-to-sinks) |
| `level`                                                                                                               | `jspdlog.h`       | spdlog's level type of either version                            | [spdlog v1 and v2](#spdlog-v1-and-v2)               |
| `level_from_name`                                                                                                     | `jspdlog.h`       | A level from its name, empty for an unknown one                  | [FAQ](#faq)                                         |
| `fields`                                                                                                              | `jspdlog.h`       | Typed keys and values, serialized when built                     | [Fields](#fields-and-child-loggers)                 |
| `raw_json`                                                                                                            | `jspdlog.h`       | Pre-serialized JSON as a value                                   | [JSON libraries](#json-libraries)                   |
| `redacted`, `masked`                                                                                                  | `jspdlog.h`       | Hide a sensitive value                                           | [Sensitive values](#sensitive-values)               |
| `as_hex`, `as_base64`                                                                                                 | `jspdlog.h`       | Bytes as a string                                                | [Bytes](#bytes)                                     |
| `json_writer`, `serializer`, `jspdlog_serialize`                                                                      | `jspdlog.h`       | The JSON form of your own types                                  | [Your own types](#your-own-types)                   |
| `json_options`                                                                                                        | `jspdlog.h`       | The schema of a sink's lines                                     | [Configuring the line](#configuring-the-line)       |
| `timestamp_options`, `timestamp_format`                                                                               | `jspdlog.h`       | The timestamp group of the options and its formats               | [Configuring the line](#configuring-the-line)       |
| `source_options`, `exception_options`                                                                                 | `jspdlog.h`       | The call site and exception groups of the options                | [Configuring the line](#configuring-the-line)       |
| `level_name_table`                                                                                                    | `jspdlog.h`       | The type of `json_options::level_names`                          | [Configuring the line](#configuring-the-line)       |
| `presets::ecs`, `gcp`, `datadog`, `otel`                                                                              | `presets.h`       | Filled `json_options` for common schemas                         | [Schema presets](#schema-presets)                   |
| `json_formatter`, `install_json_formatter`                                                                            | `jspdlog.h`       | The formatter of a sink                                          | [How it works](#how-it-works)                       |
| `reserved_keys`, `JSPDLOG_ASSERT`                                                                                     | `jspdlog.h`       | Find keys a line writes twice                                    | [Reserved keys](#reserved-keys-and-duplicate-keys)  |
| `call_site`, `located_logger`                                                                                         | `jspdlog.h`       | Log for your caller                                              | [Call sites](#call-sites)                           |
| `message_t`                                                                                                           | `jspdlog.h`       | The message parameter of a wrapper that forwards a format string | [Call sites](#call-sites)                           |
| `JSPDLOG_TRACE` ... `JSPDLOG_CRITICAL`, `JSPDLOG_LOG`, `JSPDLOG_ACTIVE_LEVEL`                                         | `macros.h`        | Level macros                                                     | [Level macros](#level-macros-and-skipping-work)     |
| `error_handler`, `error_report_options`                                                                               | `error_handler.h` | Report logging errors as JSON                                    | [Errors](#errors-and-the-error-handler)             |
| `make_stdout_logger`, `make_stderr_logger`, `make_file_logger`, `make_rotating_file_logger`, `make_daily_file_logger` | `factories.h`     | Common loggers                                                   | [Factories](#factories)                             |
| `make_async_logger`, `overflow_policy`                                                                                | `factories.h`     | A logger with a worker thread of its own                         | [Factories](#factories)                             |
| `factory_options`, `file_options`, `rotating_options`, `daily_options`, `async_options`                               | `factories.h`     | Settings of the factories                                        | [Factories](#factories)                             |
| `trace_context`, `parse_traceparent`, `trace_keys`, `trace_fields`                                                    | `trace.h`         | W3C trace context as fields                                      | [Trace context](#trace-context)                     |
| `presets::ecs_trace_fields`, `gcp_trace_fields`, `datadog_trace_fields`                                               | `trace.h`         | Trace context under a schema's names                             | [Trace context](#trace-context)                     |
| `testing::capture_sink`, `make_capture_logger`, `stable_options`, `capture`                                           | `testing.h`       | Keep lines for tests                                             | [Testing](#testing-your-logging)                    |
| `serializer<nlohmann::basic_json>`                                                                                    | `nlohmann.h`      | nlohmann/json values                                             | [JSON libraries](#json-libraries)                   |

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for building, testing, code style and releases, and [SECURITY.md](SECURITY.md)
for reporting vulnerabilities.

## License

[MIT](LICENSE)
