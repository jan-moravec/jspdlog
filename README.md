# jspdlog

[![CI](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml)
[![Coverage](https://codecov.io/gh/jan-moravec/jspdlog/branch/main/graph/badge.svg)](https://codecov.io/gh/jan-moravec/jspdlog)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows%20%7C%20macOS-blue)
[![License: MIT](https://img.shields.io/github/license/jan-moravec/jspdlog.svg)](LICENSE)

Structured JSON logging for C++17, built on [spdlog](https://github.com/gabime/spdlog). Each logged event is a JSON
object on its own line, with typed fields that log tools can search and filter. You keep spdlog's sinks, levels and
async logging.

```cpp
logger.info({"user_id", 42}, "hello {}", "world");
```

```json
{"timestamp":"2026-05-13T09:00:00.000+02:00","logger":"app","level":"info","process":1234,"thread":5678,"user_id":42,"message":"hello world"}
```

The latest release is 0.10.0. This README follows the main branch. For a release, read the README at its tag, such as
the [0.10.0 README](https://github.com/jan-moravec/jspdlog/tree/v0.10.0#readme). Until 1.0, a release may change the
API. [CHANGELOG.md](CHANGELOG.md) lists breaking changes. From 1.0, jspdlog follows [semantic versioning](#versioning).

> [!NOTE]
> jspdlog is written with AI coding agents under the maintainer's direction, and every change is reviewed and tested
> before it is merged.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=2 --minlevel=2 -->

- [Why jspdlog](#why-jspdlog)
- [Quick start](#quick-start)
- [Requirements](#requirements)
- [Install](#install)
- [Logging calls](#logging-calls)
- [Fields and child loggers](#fields-and-child-loggers)
- [Value types](#value-types)
- [Exceptions](#exceptions)
- [Configuring the output](#configuring-the-output)
- [Factories](#factories)
- [Testing your logging](#testing-your-logging)
- [Performance](#performance)
- [Skipping work when a level is off](#skipping-work-when-a-level-is-off)
- [Call sites](#call-sites)
- [Trace context](#trace-context)
- [JSON libraries](#json-libraries)
- [Errors and the error handler](#errors-and-the-error-handler)
- [Working with spdlog](#working-with-spdlog)
- [Libraries and shared modules](#libraries-and-shared-modules)
- [Guarantees and limits](#guarantees-and-limits)
- [FAQ](#faq)
- [API at a glance](#api-at-a-glance)
- [Versioning](#versioning)
- [Contributing](#contributing)
- [License](#license)

<!-- mdformat-toc end -->

## Why jspdlog

A plain text log line is written for people. To search it, a log tool needs a parser for each format, and the parser
breaks when the text changes. A structured line is a JSON object with named fields, so tools read it as it is:

- **Search by field.** Filter on `user_id = 42` or `status >= 500` instead of matching text.
- **Typed values.** Numbers stay numbers, so you can sum, average and chart them.
- **Correlation.** A shared field, such as a request ID or a trace ID, joins the lines of one request across functions,
  threads and services.
- **No parsing rules.** Elasticsearch, Google Cloud Logging, Datadog and CloudWatch read JSON lines directly.

With jspdlog you bind the context once. When you handle a request, bind the request ID to a child logger and pass that
logger on. Every line written through it, in any function and on any thread, carries the request ID:

```cpp
void handle(const jspdlog::json_logger &logger, const request &req)
{
    const auto log = logger.with({"request_id", req.id, "user_id", req.user});
    log.info("request started");
    load_cart(log, req.cart_id);  // lines in load_cart carry request_id and user_id too
}
```

To find everything that happened to one request, filter on `request_id`.

### Why not plain spdlog

spdlog writes text lines and has no JSON output. You can set a pattern that looks like JSON, such as
`{"message":"%v"}`, but spdlog does not escape the message. A double quote or a line break in a message breaks the
line, and every value ends up as text inside the message.

jspdlog writes real JSON on top of spdlog, and context belongs to a logger object that you pass on. Other C++ loggers
handle context differently. Quill writes JSON, but it takes field names from placeholders in the message and keeps
context in thread-local storage. Boost.Log attaches context as attributes of a scope or a thread. Thread-local context
gets lost when work moves to another thread or a coroutine. A logger that you pass along keeps it.

### What else you get

- **JSON and UTF-8 output.** The formatter escapes messages from both jspdlog and other code using the same sinks.
  Custom serializers and raw JSON must also produce valid output; see [Guarantees and limits](#guarantees-and-limits).
- **Fields keep their type.** Numbers stay numbers and booleans stay booleans. Optionals, enums, durations, time points,
  containers and your own types have a JSON form too.
- **No macros and no globals.** Loggers are plain objects, and the call site is recorded without a macro. Optional
  macros can skip evaluating the arguments when a level is off.
- **Ready for log pipelines.** One function call sets the field names of Elastic ECS, OpenTelemetry, Google Cloud
  Logging or Datadog. Long lines can be shortened to fit a size limit, subject to a minimum for required fields.
- **Logging never throws.** Logging calls are `noexcept`, so you can log in destructors and `catch` blocks.
- **Low overhead.** A line costs about a tenth of a microsecond more than plain spdlog text. See
  [Performance](#performance).
- **One header.** The core needs only spdlog, v1.x (1.12 or newer) or v2.x. Small optional headers add factories,
  presets, macros, trace context, test helpers and support for nlohmann/json, RapidJSON, Boost.JSON and glaze.

## Quick start

Add jspdlog to a CMake project:

```cmake
include(FetchContent)
FetchContent_Declare(jspdlog GIT_REPOSITORY https://github.com/jan-moravec/jspdlog.git GIT_TAG v0.10.0)
FetchContent_MakeAvailable(jspdlog)
target_link_libraries(my_app PRIVATE jspdlog::jspdlog)
```

This pins the latest release. To use changes that are not released yet, add a checkout of the main branch instead, for
example with `add_subdirectory`.

Create a logger and log:

```cpp
#include <jspdlog/factories.h>

int main()
{
    const auto logger = jspdlog::make_stdout_logger("app");

    logger.info("hello {}", "world");
    logger.warn({"queue_depth", 42, "ok", true}, "slow path hit");

    // A child logger with bound fields. The parent does not change.
    auto request = logger.with({"request_id", "abc-123"});
    request.info("request started");
}
```

```text
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"message":"hello world"}
{"timestamp":"...","logger":"app","level":"warning","process":...,"thread":...,"queue_depth":42,"ok":true,"message":"slow path hit"}
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"request_id":"abc-123","message":"request started"}
```

The [example/](example) directory has 17 small programs, one per topic. They are built when jspdlog is the top-level
project.

## Requirements

- C++17 or newer, with exceptions enabled.
- spdlog v1.x (1.12 or newer) or v2.x, and the {fmt} library it uses. If your project has no spdlog, CMake fetches
  spdlog v1.17.0.
- CMake 3.16 or newer, if you build with CMake.
- On MSVC, the `/utf-8` compiler option, which {fmt} needs. The CMake target adds it for you.

CI builds and tests jspdlog with GCC 11, 13 and 14, Clang 15, 18 and 23, AppleClang and MSVC for x64 and x86. It uses
C++17 and C++20 on Linux, macOS and Windows, and C++23 on Linux.

## Install

The library is one header, [include/jspdlog/jspdlog.h](include/jspdlog/jspdlog.h). Each optional header next to it adds
one feature:

| Header                                                       | Adds                                                             | Needs besides the core header                  |
| ------------------------------------------------------------ | ---------------------------------------------------------------- | ---------------------------------------------- |
| [`jspdlog/factories.h`](include/jspdlog/factories.h)         | [Factories](#factories) for console, file and async loggers      | spdlog's stdout, file and async parts          |
| [`jspdlog/macros.h`](include/jspdlog/macros.h)               | [Level macros](#skipping-work-when-a-level-is-off)               | nothing                                        |
| [`jspdlog/presets.h`](include/jspdlog/presets.h)             | [Schema presets](#schema-presets)                                | nothing                                        |
| [`jspdlog/error_handler.h`](include/jspdlog/error_handler.h) | An [error handler](#errors-and-the-error-handler) that logs JSON | nothing                                        |
| [`jspdlog/testing.h`](include/jspdlog/testing.h)             | A sink that [keeps lines for tests](#testing-your-logging)       | spdlog's `base_sink`                           |
| [`jspdlog/trace.h`](include/jspdlog/trace.h)                 | W3C [trace context](#trace-context) as fields                    | nothing                                        |
| [`jspdlog/nlohmann.h`](include/jspdlog/nlohmann.h)           | `nlohmann::json` as a [field value](#json-libraries)             | nlohmann/json 3.10 or newer, which you provide |
| [`jspdlog/rapidjson.h`](include/jspdlog/rapidjson.h)         | `rapidjson::Value` as a [field value](#json-libraries)           | RapidJSON, which you provide                   |
| [`jspdlog/boost_json.h`](include/jspdlog/boost_json.h)       | `boost::json::value` as a [field value](#json-libraries)         | Boost.JSON 1.75 or newer                       |
| [`jspdlog/glaze.h`](include/jspdlog/glaze.h)                 | Types that glaze writes as [field values](#json-libraries)       | glaze and C++23, which you provide             |

Choose one way to add jspdlog to your project:

- **CMake FetchContent**, as in the [Quick start](#quick-start).
- **add_subdirectory(extern/jspdlog)**, then link `jspdlog::jspdlog`.
- **find_package(jspdlog CONFIG REQUIRED)** after `cmake --install`.
- **vcpkg or Conan**, from a checkout of this repository. See below.
- **Copy the directory** [include/jspdlog](include/jspdlog) into your project. On MSVC, compile with `/utf-8`.

### Which spdlog CMake uses

jspdlog uses your project's spdlog if it finds one. That is an `spdlog::spdlog` target that you added before jspdlog
with `add_subdirectory` or FetchContent, or an installed spdlog that `find_package` finds. Otherwise jspdlog fetches
spdlog at `JSPDLOG_SPDLOG_GIT_TAG`.

spdlog v2 has no release yet. To use it, add it yourself, or set `JSPDLOG_SPDLOG_GIT_TAG` to a commit of its `v2.x`
branch. CI tests commit `d24088deaa441a79267df8ae3dbc567fbe2a5e03`.

| CMake option             | Default        | Description                                                   |
| ------------------------ | -------------- | ------------------------------------------------------------- |
| `JSPDLOG_SPDLOG_GIT_TAG` | `v1.17.0`      | spdlog tag or commit to fetch when your project has none.     |
| `JSPDLOG_BUILD_TESTS`    | top-level only | Build the Catch2 tests.                                       |
| `JSPDLOG_BUILD_EXAMPLES` | top-level only | Build the programs in [example/](example).                    |
| `JSPDLOG_INSTALL`        | top-level only | Generate install rules for the headers and the CMake package. |

The options for fuzzing and benchmarks are in [CONTRIBUTING.md](CONTRIBUTING.md#build-options).

### vcpkg and Conan

jspdlog is not in the vcpkg registry or in ConanCenter yet. This repository has a vcpkg port and a Conan recipe, and CI
tests both on Linux and Windows. Both use the spdlog of the package manager, which is v1. Both give you the target
`jspdlog::jspdlog` through `find_package(jspdlog CONFIG REQUIRED)`.

**vcpkg.** The [port](packaging/vcpkg/ports/jspdlog) downloads the release named in its `vcpkg.json`:

```sh
vcpkg install jspdlog --overlay-ports=packaging/vcpkg/ports
```

To build your own checkout instead, see [CONTRIBUTING.md](CONTRIBUTING.md#vcpkg-port).

**Conan 2.** Create the package in your local cache. Then require `jspdlog/<version>`, using the version in
[conanfile.py](conanfile.py). Your profile needs C++17 or newer.

```sh
conan create . --build=missing -s compiler.cppstd=17
```

## Logging calls

Each level has its own function, named `trace`, `debug`, `info`, `warn`, `error` and `critical`. Each takes a message,
fields, or both. `log` takes the level as its first argument.

```cpp
logger.info("loaded {} items", n);    // a format string with arguments, checked at compile time
logger.info(text);                    // a string, written as it is
logger.info({"items", n});            // fields only, no message
logger.info({"items", n}, "loaded");  // fields and a message
logger.log(jspdlog::level::warn, "disk {}% full", pct);
```

- With arguments, the message is a format string. The compiler checks it where it can. In {fmt} mode, use
  `fmt::runtime(s)` for a format string known only at run time.
- Each argument needs its own `{}`. So `info("user_id", 42)` does not compile instead of dropping the 42. Put typed
  values in fields. A format string with explicit indexes or names, such as `{0}`, is not checked this way. Before C++20
  the check runs at run time, through `JSPDLOG_ASSERT`. In every build, a message that used none of its arguments then
  usually ends with `<jspdlog: the format string has fewer {} than arguments>`. A release build usually does not report
  a message that used only some of them, or whose format string has escaped braces, such as `"{{id}} done"`.
- Without arguments, the string is written as it is, braces included, as in spdlog. This works for a literal, a
  `std::string`, a `std::string_view`, a `const char*` and a `char` buffer. Convert other string types first, for
  example `info(fmt::to_string(buf))`.
- The message is always a JSON string. A single argument that is not a string, such as `info(42)`, does not compile. To
  keep the type of a value, put it in a field, as in `info({"value", 42})`.
- A braced list needs a value for each key. `info({"user_id"})` does not compile, with or without a message after it.
- Each form can also take an [exception](#exceptions) as its first argument.

Example: [01_console.cpp](example/01_console.cpp).

## Fields and child loggers

Fields are keys and values. Pass them in the call as a braced list, or build a `jspdlog::fields` object for fields you
reuse:

```cpp
logger.info({"user_id", 42, "admin", false, "ratio", 0.25, "name", "ada"}, "login");
// ...,"user_id":42,"admin":false,"ratio":0.25,"name":"ada","message":"login"}

jspdlog::fields order{"order_id", 17, "currency", "EUR"};
order.set("total", 12.5);
logger.info(order, "paid");
```

`with()` returns a child logger that adds its fields to every line it writes. Inner code gets the context without
changing the caller's logger:

```cpp
void handle(const jspdlog::json_logger &log, const request &req)
{
    const auto req_log = log.with({"request_id", req.id, "user_id", req.user});
    req_log.info("started");
    process(req_log, req);  // every line inside carries request_id and user_id
}
```

About loggers:

- **Copies and children are cheap.** A logger is two shared pointers. Copies and children share the `spdlog::logger`,
  so they also share its level, sinks and error handler. Calling `set_level` on a child changes the parent too. To get a
  logger with its own name and level, use `clone(name)`. The clone writes to the same sinks and keeps the bound fields.
- **Thread safety.** Bound fields never change after `with()` returns. Threads can log through a logger, its copies and
  its children at the same time when the sinks are thread-safe. The logging calls are `const`, so pass loggers as
  `const jspdlog::json_logger &`.
- **Null logger.** A default-constructed or moved-from `json_logger` writes nothing. C++ still evaluates call
  arguments before the call. A class can hold a null logger as a member and assign it later. Use `if (log)` to check it.

About fields:

- **Order.** A line holds the header fields, the sink's [static fields](#static-fields), the fields of outer loggers,
  the fields of inner loggers, the fields of the call, the exception and the message, in this order. Keys stay in the
  order in which they were first added.
- **Braced lists defer serialization.** They hold references, and their values are serialized only when the line is
  processed. Argument expressions are still evaluated before the call. A list takes at most 16 pairs; for more, build a
  `fields` object, which is serialized as you build it.
- **Keys are written as given.** A `fields` object throws `std::invalid_argument` for a key that contains a quote, a
  backslash, a control character or invalid UTF-8. So do `with()` and `static_fields`, which use `fields`. A braced list
  cannot throw, so it escapes such a key instead. If key names come from data, put them in a map value, whose keys are
  always escaped.

Example: [03_fields.cpp](example/03_fields.cpp).

### Duplicate keys

A key should appear only once in a line. Here is how jspdlog handles keys that repeat.

**Bound fields are merged.** If a child logger binds a key that its parent already bound, the child's value replaces
the parent's value. The key keeps its place in the line.

**The fields of a call are not checked.** jspdlog adds them to the line as they are, which keeps logging fast. So the
line has the key twice when a field of the call uses the same key as:

- a field bound with `with()`,
- another field of the same call, or
- a key that the line writes itself, such as `message`, `level` or a static field. These are the **reserved keys**.

```cpp
const auto child = logger.with({"user", "ada"});
child.info({"user", "bob"}, "hi");
// ...,"user":"ada","user":"bob","message":"hi"}
```

jspdlog writes such a line as it is. There are three ways to find these mistakes.

**When a line is written**, set `on_duplicate_key` in the options of the sink. It is empty by default, so you pay for
the check only if you ask for it. jspdlog calls it with the first repeated key of a line, the logger name and the call
site. `terminate_on_duplicate_key` prints them and ends the program. In production, count or record the key instead:

```cpp
jspdlog::json_options options;
options.on_duplicate_key = jspdlog::terminate_on_duplicate_key;

options.on_duplicate_key = [](const jspdlog::duplicate_key &) { ++repeated_keys; };  // your std::atomic counter
```

The check compares every key of a line with every earlier one, so it costs more the more fields a line has. A line with
2 fields takes about 1.2 times as many CPU instructions as without the check, one with 8 fields about 2 times, and one
with 16 fields about 3.6 times. Your function runs while the sink is locked, so it must not log to that sink. If it
throws, that sink drops the line and the [error handler](#errors-and-the-error-handler) is called.

**In tests**, `testing::stable_options()` sets `terminate_on_duplicate_key`, so a [capture
logger](#testing-your-logging) ends the program on a repeated key.

**Before you log**, call `jspdlog::reserved_keys(options)`. It returns the keys that a field must not use in a
sink with these options:

```cpp
for (const std::string &key : jspdlog::reserved_keys(options))
{
    assert(!request_fields.contains(key));
}
```

The list does not include the exception key, `error` by default. That key is reserved only in lines that log an
exception. If you pass fields to exception calls, check `options.exception.key` too.

### Your own assert

jspdlog checks its own use through `JSPDLOG_ASSERT`, which calls `assert` by default. It finds a serializer that does
not write exactly one value, a null pointer as a key and, before C++20, a format string with fewer `{}` than arguments.
To run these checks in release builds too, define your own macro. Define it the same way in every source file, before
you include jspdlog.

The inline functions of jspdlog use `JSPDLOG_ASSERT`. So the macro and `NDEBUG` must be the same in every source file of
a program, also in debug builds without your own macro. Otherwise the program breaks the one definition rule, as it does
with `assert` in any inline function.

```cpp
void report_misuse(const char *what);  // your function; it must not log through the sink that writes the line

#define JSPDLOG_ASSERT(cond, msg) ((cond) ? void() : report_misuse(msg))
#include <jspdlog/jspdlog.h>
```

Two reports depend on the text of a line, not on the program. They are a payload with another module's token and a
payload of another jspdlog version. Text logged through a plain `spdlog::logger` can trigger them, so a handler that
runs in production should log or count them, not abort. Both messages start with "jspdlog: a payload".

## Value types

Values keep their JSON type when they are nested. So
`std::map<std::string, std::optional<std::vector<int>>>` and `std::vector<jspdlog::fields>` work. The
[nesting limit](#guarantees-and-limits) is 256 objects and arrays.

| C++ type                                                                    | JSON                                                                                                             |
| --------------------------------------------------------------------------- | ---------------------------------------------------------------------------------------------------------------- |
| `std::string`, `std::string_view`, `const char*`, `char`                    | string (a null `const char*` is `null`)                                                                          |
| `bool`, integers, `std::byte`                                               | `true` / `false`, number                                                                                         |
| `float`, `double`, `long double`                                            | number; `2.0` keeps `.0`; NaN and Inf are `null`                                                                 |
| `std::nullptr_t`, `std::nullopt_t`, `std::monostate`                        | `null`                                                                                                           |
| `std::optional<T>`                                                          | the value, or `null` when empty                                                                                  |
| enums                                                                       | the name if {fmt} has a formatter for the enum, otherwise the number                                             |
| `std::filesystem::path`                                                     | UTF-8 string                                                                                                     |
| `std::chrono::duration`                                                     | milliseconds as a number                                                                                         |
| `std::chrono::system_clock::time_point`                                     | RFC 3339 UTC string with milliseconds, `"2026-11-23T08:00:00.123Z"`                                              |
| ranges (`vector`, `array`, `span`, `list`, `set`, C arrays)                 | array                                                                                                            |
| maps whose key converts to `std::string_view`                               | object, in the iteration order of the map                                                                        |
| `std::pair`, `std::tuple`, maps with other keys                             | array (`[key, value]` pairs for such maps)                                                                       |
| `std::variant`                                                              | the active alternative; `null` when valueless                                                                    |
| `std::exception` and derived types, `std::exception_ptr`, `std::error_code` | object with `type`, `message`, `cause`, and `code` and `category` for error codes, see [Exceptions](#exceptions) |
| `jspdlog::fields`                                                           | nested object                                                                                                    |
| `jspdlog::raw_json{"..."}`                                                  | inserted as is, not checked (an empty or blank string is `null`)                                                 |
| your own types                                                              | through `jspdlog_serialize` or `jspdlog::serializer`, below                                                      |

- **Durations** are integers when each tick is a whole number of milliseconds, as for `milliseconds` and `seconds`.
  Other durations, such as `microseconds` or floating-point ones, are floats that keep `.0`. So the JSON type depends
  only on the C++ type. Put the unit in the key, for example `elapsed_ms`.
- **Time points** are always written in UTC, whatever time zone the logger uses. Only `system_clock` time points
  compile. Convert other clocks first.
- **Enums** are written as a name only if they have a `fmt::formatter` or a `format_as`. `std::byte` is always a
  number.
- Wide characters, and pointers other than `const char*`, do not compile.

Example: [09_value_types.cpp](example/09_value_types.cpp).

### Your own types

Write a `jspdlog_serialize` function next to your type, in the same namespace. jspdlog finds it through
argument-dependent lookup. You do not need a JSON library:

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

For a type in a namespace you do not own, specialize `jspdlog::serializer`:

```cpp
template <>
struct jspdlog::serializer<QString>
{
    static void write(jspdlog::json_writer &w, const QString &s) { w.value(s.toStdString()); }
};
```

An enum has no function that argument-dependent lookup must find, so a specialization suits a project with other naming
rules too:

```cpp
enum class state { idle, busy };

template <>
struct jspdlog::serializer<state>
{
    static void write(jspdlog::json_writer &w, state s) { w.value(s == state::idle ? "idle" : "busy"); }
};
```

Declare the specialization in a header that every source file includes before it logs the type, best next to the type
itself. If one source file logs the type without seeing it, the program breaks the one definition rule, and the
compiler does not warn. The value is then written as a number or a name. The same holds for `jspdlog_serialize` and
`format_as`.

The writer adds the commas for you. In an object, call `key` before each value. In an array, call `value` for each
element. `member(k, v)` does both in one call. A serializer must write exactly one value, and only debug builds check
this. Your serializer takes priority over the built-in forms. Only booleans, numbers, characters, C strings and
jspdlog's own types, such as `fields` and `raw_json`, cannot be changed.

### Sensitive values

Wrap a value that must not appear in a log:

```cpp
logger.info({"email", jspdlog::redacted(email)}, "signed up");  // "email":"[redacted]"
logger.info({"card", jspdlog::masked(card, 4)}, "charged");      // "card":"************4242"
```

`redacted(v)` never reads the value, whatever its type. `masked(text, keep_last)` replaces every character except the
last `keep_last` with `*`. Both hide only the value you wrap. If a message or another field repeats it, it is not
hidden there. There is no redaction by key name.

A text of `keep_last` characters or fewer is masked completely. A longer text always shows its last `keep_last`
characters, so choose `keep_last` well below the length of the shortest secret.

### Bytes

By default a range is written element by element. `std::byte` and `unsigned char` become numbers, and `char` becomes a
one-character string. To write bytes as one string, use `as_hex(bytes)` for lowercase hex, or `as_base64(bytes)` for
standard Base64 with padding. Both take a contiguous range of `std::byte`, `unsigned char` or `char`.

```cpp
logger.debug({"frame", jspdlog::as_hex(bytes)});     // "frame":"0a1bff"
logger.debug({"frame", jspdlog::as_base64(bytes)});  // "frame":"Chv/"
```

`masked`, `as_hex` and `as_base64` keep a reference to a variable you pass them, and take ownership of a temporary. In
a [lazy value](#skipping-work-when-a-level-is-off), pass them a temporary or a variable that outlives the call. Never
pass a local variable of the lambda:

```cpp
logger.debug({"frame", [&] { return jspdlog::as_hex(read_frame()); }});  // correct, the bytes are moved in
logger.debug({"frame", [&] { auto f = read_frame(); return jspdlog::as_hex(f); }});  // wrong, f no longer exists
```

## Exceptions

Pass the exception as the first argument. Fields, a message, or both can follow. The exception is written under
`error`, with its type, its message, and the nested causes that `std::throw_with_nested` adds, up to eight levels deep:

```cpp
try { db.connect(); }
catch (const std::exception &ex)
{
    logger.error(ex, {"host", host}, "connect failed");
}
// {...,"level":"error","host":"db1","error":{"type":"std::system_error","message":"connect: Connection refused","code":111,"category":"generic"},"message":"connect failed"}

try { run(); }
catch (...) { logger.error(std::current_exception(), {"job", id}, "job failed"); }
```

- The first argument can be anything derived from `std::exception`, a `std::exception_ptr` or a `std::error_code`. A
  null pointer is written as `"error":null`. An exception that is not a `std::exception` is written as
  `{"type":"unknown"}`.

- A `std::error_code` has no exception around it, so you can log it as it is. It works in every call form and in the
  macros. Its type is `std::error_code`, its message is `ec.message()`, and its `code` and `category` follow:

  ```cpp
  logger.warn(ec, {"peer", peer}, "accepting a client failed");
  // ...,"peer":"10.0.0.7:5120","error":{"type":"std::error_code","message":"Connection reset by peer","code":104,"category":"system"},"message":"accepting a client failed"}
  ```

  The message depends on the system and the standard library, so filter on `code` and `category`. A code of 0 is
  written like any other, and a category without a name gives an empty string.

- A `std::system_error` has `code` and `category` too, also as a nested cause. That includes
  `std::filesystem::filesystem_error` and `std::ios_base::failure`, which derive from it. Finding the type needs RTTI.
  libstdc++ with the old string ABI is the one exception, because its `ios_base::failure` does not derive from
  `std::system_error`.

- The exception comes after the fields of the line, just before the message. To rename its key or members, set
  `json_options::exception`.

- The type name is the dynamic type, demangled, and it is the same on GCC, Clang and MSVC, for example
  `std::runtime_error` or `shop::payment_error`. Without RTTI the type is always `std::exception`, and causes are not
  written.

- The exception is serialized only when the line is processed; argument expressions are still evaluated before the
  call.

- An exception can also be a field value, as in `{"cause", ex}`. It is then written as an object with `type`, `message`
  and `cause`, and with `code` and `category` for a `std::error_code` or a `std::system_error`. A value always has
  these member names. The call form uses the names of `json_options::exception`.

Examples: [14_exception_ptr.cpp](example/14_exception_ptr.cpp), [11_presets.cpp](example/11_presets.cpp).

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
[Options belong to sinks](#options-belong-to-sinks).

| Option                           | Default             | Meaning                                                  |
| -------------------------------- | ------------------- | -------------------------------------------------------- |
| `timestamp`                      | see below           | the timestamp                                            |
| `logger_key`, `level_key`        | `logger`, `level`   | header keys; `std::nullopt` leaves one out               |
| `severity_key`                   | off                 | a numeric severity after the level                       |
| `process_key`, `thread_key`      | `process`, `thread` | header keys; `std::nullopt` leaves one out               |
| `source`                         | off                 | the [call site](#call-sites), below                      |
| `message_key`                    | `message`           | the message                                              |
| `exception`                      | see below           | the exception of an [exception call](#exceptions)        |
| `level_names`                    | spdlog's            | the seven level names, trace to off                      |
| `severity_numbers`               | OpenTelemetry's     | trace 1, debug 5, info 9, warn 13, error 17, critical 21 |
| `eol`                            | `"\n"`              | the line ending, the same on every platform              |
| `static_fields`                  | none                | fields written in every line, below                      |
| `max_line_size`, `truncated_key` | off, `truncated`    | see [Long lines](#long-lines)                            |
| `on_duplicate_key`               | none                | see [Duplicate keys](#duplicate-keys)                    |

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
as `service.name` or `ecs.version`. For request context, use [`with()`](#fields-and-child-loggers) instead.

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
[11_presets.cpp](example/11_presets.cpp).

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

## Factories

[`jspdlog/factories.h`](include/jspdlog/factories.h) creates the most common loggers. You do not need to include any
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

The file factories take a `std::filesystem::path`, so a string, a wide string or a path all work. For a file sink that you
create yourself, `jspdlog::to_filename(path)` gives the form that your spdlog expects. On Windows with spdlog v1, names
are narrow unless spdlog is built with `SPDLOG_WCHAR_FILENAMES`. A name that the ANSI code page cannot represent then
makes the factory throw `spdlog::spdlog_ex`. Set the macro through spdlog's own CMake option or in its `tweakme.h`.
Defining it only in your own project does not match a prebuilt spdlog.

spdlog's file sinks are safe for several threads, but not for several processes. When one process rotates the file, the
others do not know about it. Let one process write each file, or give each process its own file name, for example with
the process id in it.

Example: [12_factories.cpp](example/12_factories.cpp).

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

To build an async logger yourself, see [Async logging](#async-logging). Example: [05_async.cpp](example/05_async.cpp).

## Testing your logging

[`jspdlog/testing.h`](include/jspdlog/testing.h) lets a test check what your code logs. `make_capture_logger` returns a
logger at level trace and a `capture_sink`. The sink keeps every line in memory, without the line ending.

```cpp
#include <jspdlog/testing.h>

TEST_CASE("checkout logs the order id")
{
    auto [log, sink] = jspdlog::testing::make_capture_logger();
    checkout(log, order{42});
    CHECK(sink->last() == R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})");
}
```

- The default options, `testing::stable_options()`, leave out the timestamp, process and thread. These change from run
  to run, and without them you can compare whole lines. You can pass a logger name and other options to
  `make_capture_logger`.
- `lines()` returns a copy of all lines, `last()` returns the newest line or an empty string, and `clear()` removes all
  lines. All three are safe to call while other threads log.
- `lines_with(message)` returns the lines whose top-level `message` is exactly that text. Pass the key of your preset as
  the second argument, for example `"body"` for `otel()`.
- `value_of(line, key)` returns the JSON text of a top-level value, `keys_of(line)` lists the top-level keys in order,
  and `duplicate_keys(line)` lists the keys that repeat. They return copies of the raw text, as the line has it: a number
  is `42`, and a string keeps its quotes and escapes. Keys inside nested objects and arrays are not looked at. They
  throw `std::invalid_argument` for text that is not one JSON object. For other typed values, parse the line with a JSON
  library.
- `string_of(line, key)` returns a top-level string value decoded, without quotes and escapes, so you can compare it or
  search it. It throws `std::invalid_argument` when the value is not a string, such as a number or `null`. For a nested
  string, pass it the object that `value_of` returns:
  `string_of(*value_of(sink->last(), "source"), "file") == "main.cpp"`.
- `stable_options()` also ends the program when a line has a key twice, in every build. For a test that allows such
  lines, clear `on_duplicate_key` in the options, and find the keys with `duplicate_keys`.

Example: [15_testing.cpp](example/15_testing.cpp).

## Performance

Logging 10,000 lines per second with jspdlog takes about 0.1 percent of one CPU core more than plain spdlog text. That
is about 75 to 115 nanoseconds per line, with the default settings of both.

The table shows the time for one log call on one thread, with a sink that formats each line and throws it away. The
message is `lost the connection to db1.example.com, trying again in 5 seconds (attempt 2 of 10)`.

| One log call                              | Linux, Clang 21 | Linux, GCC 13 | Windows, MSVC |
| ----------------------------------------- | --------------: | ------------: | ------------: |
| **Time, logger, level and message**       |                 |               |               |
| spdlog text (default pattern)             |          115 ns |        105 ns |        165 ns |
| jspdlog                                   |          165 ns |        165 ns |        250 ns |
| **The same, with process and thread ids** |                 |               |               |
| spdlog text                               |          255 ns |        235 ns |        230 ns |
| jspdlog (default options)                 |          190 ns |        190 ns |        280 ns |

- **The process id is slow in spdlog on Linux.** spdlog asks the system for it on every line, and jspdlog remembers it.
  That is a large part of the difference in the last two rows.
- **Short messages show the overhead more**, because most of it is a fixed cost per line. With the default options,
  `request 42 handled in 7 ms` takes about twice as long as with spdlog's default pattern.
- **Writing to a file takes about 1.7 times as long** as with spdlog's default pattern, because a JSON line has more
  bytes.
- **A field costs about 20 to 30 ns.** Bound fields are serialized once, when you call `with`, and then only copied.
- **A level that is off costs a few nanoseconds.** See
  [Skipping work when a level is off](#skipping-work-when-a-level-is-off).
- **A spdlog pattern that only looks like JSON is not a safe shortcut.** It is slower than jspdlog on Linux and about as
  fast on Windows, and a quote in a message breaks the line. See [Why not plain spdlog](#why-not-plain-spdlog).

The numbers come from one machine, with Linux running in WSL 2, as the best of 15 runs, and are rounded. They are for
the main branch and version 0.10.0. Version 0.9.0 is slower. To measure on your own machine, run `jspdlog_overhead` as
described in [CONTRIBUTING.md](CONTRIBUTING.md#benchmarks).

## Skipping work when a level is off

When a level is off, jspdlog normally serializes nothing. With spdlog v1 backtrace enabled, calls below the level can
still be processed and stored. C++ also evaluates function arguments before the call, so an expensive argument is still
computed. There are three ways to avoid that work:

- **Lazy values.** Put a lambda in a braced list. It runs only if the logger processes the call, even if a sink later
  filters it out. It runs in the calling thread, so capturing by reference is safe, also with async logging. `fields`
  objects and `with()` do not take lambdas.

  ```cpp
  logger.debug({"id", q.id, "plan", [&] { return explain(q); }}, "planned");
  ```

- **`should_log(level)`.** Check it before a block of code that only prepares something to log.

- **Level macros.** `jspdlog/macros.h` has `JSPDLOG_TRACE`, `JSPDLOG_DEBUG`, `JSPDLOG_INFO`, `JSPDLOG_WARN`,
  `JSPDLOG_ERROR`, `JSPDLOG_CRITICAL` and `JSPDLOG_LOG(logger, level, ...)`. They take the same arguments as the member
  functions. When the level is off, they evaluate nothing, neither fields nor format arguments. The logger argument can
  reach the logger through a temporary, as in `JSPDLOG_INFO(holder{log}.logger(), "x")`, because the temporary lives
  until the call returns. Before C++20 the logger argument cannot contain a lambda.

  ```cpp
  JSPDLOG_DEBUG(logger, {"plan", explain(q)}, "planned {}", describe(q));
  ```

The macros are also the only way to remove calls at compile time. Define `JSPDLOG_ACTIVE_LEVEL` to one of spdlog's
`SPDLOG_LEVEL_*` values, and the macros below that level are removed:

```cmake
target_compile_definitions(app PRIVATE JSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)
```

- The compiler still checks a removed call, so it cannot break unnoticed.
- Only the macros read this setting. Source files with different values can be linked together. The setting is
  independent of `SPDLOG_ACTIVE_LEVEL`, and its default is trace.
- Each macro is a `do { } while (false)` statement. clang-tidy's `cppcoreguidelines-avoid-do-while` check reports it
  unless you set its `IgnoreMacros` option.
- With spdlog v1's `enable_backtrace()`, spdlog stores calls below the level for `dump_backtrace()`. Their arguments
  and lazy values then run.

Example: [10_lazy_values.cpp](example/10_lazy_values.cpp).

## Call sites

Every call records its file, line and function, without a macro. To write them, set `source.enabled` in the options.
The line then gets `"source":{"file":"main.cpp","line":12,"function":"handle"}`. The file is the base name, and the
function is the short name that your compiler gives.

A helper function that logs for its caller would record its own line. To record the caller's line instead, give the
helper a `jspdlog::call_site` parameter that defaults to `{}`, and pass it on with `at()`:

```cpp
void audit(const jspdlog::json_logger &log, std::string_view what, jspdlog::call_site where = {})
{
    log.at(where).info({"what", what}, "audit");  // records the line of audit's caller
}
```

`at(where)` returns a `located_logger`, which has every call form. It holds a copy of the logger, so you can keep it.
The level macros accept it in place of a logger, as in `JSPDLOG_INFO(log.at(where), "audit")`.

If the call site comes from somewhere else, create it with `call_site::of(file, line, function)`,
`call_site::of(spdlog::source_loc)` or, in C++20, `call_site::of(std::source_location)`. The file and function strings
must stay valid until the line is written. String literals and names from the compiler always do.

A helper that takes a message with format arguments should use `jspdlog::message_t<Args...>` as the message parameter.
The format string is then checked at compile time, as in a direct call, and the line records the helper's caller:

```cpp
template <typename... Args>
void audit(const jspdlog::json_logger &log, jspdlog::message_t<Args...> message, Args &&...args)
{
    log.warn({"audit", true}, message, std::forward<Args>(args)...);  // records the line of audit's caller
}

audit(logger, "{} items removed", n);
```

A helper that takes fields should use `const jspdlog::call_fields &` as the parameter. A braced list then stays lazy, as
in a direct call: its values are serialized only when the line is written. With `const jspdlog::fields &`, they are
serialized at every call, also when the level is off.

```cpp
void audit(const jspdlog::json_logger &log, const jspdlog::call_fields &f, jspdlog::call_site where = {})
{
    log.at(where).info(f, "audit");  // records the line of audit's caller
}

audit(logger, {"user", user, "removed", n});
```

Use `call_fields` only as a parameter. It refers to the values and does not copy them, so a variable of this type would
refer to temporaries that are gone. Clang warns about that. To keep fields, use a `fields` object.

Example: [08_source_location.cpp](example/08_source_location.cpp).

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

Example: [13_trace_context.cpp](example/13_trace_context.cpp).

## JSON libraries

The core header does not depend on a JSON library. If you already have JSON text, pass it as `raw_json`. jspdlog does
not check it, neither as JSON nor as UTF-8.

```cpp
logger.info({"items", jspdlog::raw_json{items.dump()}}, "loaded {} items", items.size());
```

Each line break in the text becomes a space, so indented JSON such as `items.dump(2)` stays on one line.

**nlohmann/json.** With [`jspdlog/nlohmann.h`](include/jspdlog/nlohmann.h), any `nlohmann::basic_json` works as a value,
also inside containers and bound fields. Include the header in every source file that logs such values. The header
writes the value part by part, as jspdlog writes its own values. Invalid UTF-8 in its strings is replaced, and a
discarded value is written as `null`.

```cpp
#include <jspdlog/nlohmann.h>

logger.info({"items", items}, "loaded {} items", items.size());
// ...,"items":["alpha","beta"],"message":"loaded 2 items"}
```

Example: [06_nlohmann_raw_json.cpp](example/06_nlohmann_raw_json.cpp).

**RapidJSON.** With [`jspdlog/rapidjson.h`](include/jspdlog/rapidjson.h), a `rapidjson::Value`, a `rapidjson::Document`
and the views that `GetObject()` and `GetArray()` return work as values. Only the UTF-8 encoding is supported. Members
keep their order, also when a name repeats.

```cpp
#include <jspdlog/rapidjson.h>

rapidjson::Document config;
config.Parse(text);
logger.info({"config", config}, "loaded");
```

**Boost.JSON.** With [`jspdlog/boost_json.h`](include/jspdlog/boost_json.h), `boost::json::value`, `object`, `array` and
`string` work as values. The header needs only the headers of Boost.JSON 1.75 or newer.

```cpp
#include <jspdlog/boost_json.h>

const boost::json::value config = boost::json::parse(text);
logger.info({"config", config}, "loaded");
```

Both headers write the value part by part through `json_writer`. So the strings are escaped and checked as jspdlog's own
are, integers stay integers, and NaN and infinity are written as `null`.

**glaze.** With [`jspdlog/glaze.h`](include/jspdlog/glaze.h), every type that glaze can reflect or that has `glz::meta`
works as a value, and so does `glz::generic`. The header needs C++23, as glaze does, and is tested with glaze 9.1. It
writes the value with `glz::write`, so it looks as glaze writes it, escapes control characters as `\u00XX` and
replaces invalid UTF-8 in that text. Types that jspdlog already writes, such as standard containers, enums or types
with a `jspdlog_serialize` function, keep jspdlog's form. An enum with `glz::meta` is still written by glaze when it
is a member of a type that glaze writes. A reflected aggregate that can be called without arguments stays a
[lazy value](#skipping-work-when-a-level-is-off), as it is without glaze.h.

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

## Errors and the error handler

**Logging calls never throw.** They are `noexcept` on spdlog v1 and v2, and so are `flush()`, `flush_on()` and
`set_level()`. You can log in destructors, in `catch` blocks and while the stack unwinds. Constructors, `with()`,
`clone()`, `fields` and the factories can throw.

If something fails inside a logging call, you get a placeholder in the line or a report from the error handler:

| What fails                                                | What happens                                               |
| --------------------------------------------------------- | ---------------------------------------------------------- |
| A serializer or lazy value                                | The value is `"<jspdlog: serializer threw: what()>"`       |
| Writing the exception of a call                           | Its type is `"<jspdlog: exception writer threw>"`          |
| Formatting the message                                    | The message is `"<jspdlog: message format threw: what()>"` |
| No `{}` for the arguments of a message, before C++20      | The message ends with a note                               |
| A sink, a flush, the async queue                          | The error handler is called                                |
| `std::bad_alloc` or a payload section too large to encode | The error handler is called, and the line is dropped       |

The guarantee has limits:

- It does not cover the arguments of a call, because they are evaluated before the call. Examples are `compute()` in
  `info("{}", compute())`, or a temporary `fields` object. In a destructor, log with a braced list, and do not build a
  `fields` object or call `with()`.
- A key type whose conversion to `std::string_view` throws ends the program.
- A `pthread_cancel` that takes effect inside a logging call ends the process.
- On an spdlog v1 async logger, a sink that throws something other than a `std::exception` ends the program, because
  the exception escapes spdlog's worker thread. An error handler that throws does the same, unless a factory installed
  it.

### The JSON error handler

spdlog's default error handler prints plain text, such as `[*** LOG ERROR ***] ...`, to stderr.
`jspdlog::error_handler` writes JSON instead, and counts the errors. The [factories](#factories) install one. For a
logger you create yourself, install it like this:

```cpp
#include <jspdlog/error_handler.h>

const jspdlog::error_handler errors(logger.name());
logger.spdlog_logger()->set_error_handler(errors);
// {"timestamp":"...","logger":"app","level":"error","dropped":3,"message":"Failed writing to file ..."}
if (errors.error_count() > 0) { /* ... */ }
```

- It writes each error as one JSON line to stderr. In `error_report_options` you can choose another stream or a sink.
  It never logs through spdlog. So a failing sink cannot make it call itself again, or deadlock spdlog v2's error
  mutex.
- It writes at most one report per `min_interval`, one second by default. It counts the reports it skips, and the next
  report carries that number as `dropped`. `dropped_key` renames that field.
- `format` sets the options of a report written to a stream. A report written to a sink uses the options of that sink's
  formatter. The report sink must not be a sink of the logger that fails.
- `error_count()` counts every call of the handler, including skipped reports. With `stream = nullptr` the handler only
  counts. Copies share the count, and one handler can serve several loggers. Lines dropped by an async overflow policy
  are not counted, and neither are placeholders. So a count of 0 does not mean that nothing was lost.
- When a sink throws something other than a `std::exception`, or a handler throws while it handles a sink error, spdlog
  v1 skips the remaining sinks and the flush for that line. For a formatted call made directly on the `spdlog::logger`,
  spdlog v1 also calls the handler a second time. A `json_logger` line reaches the handler once.
- The handler belongs to the `spdlog::logger`, so it applies to every copy and child. With an spdlog v2 `async_sink`,
  errors on the worker thread go to the sink's own handler, `async_sink::config::custom_err_handler`.

Your own error handler must not throw, and must not log through the logger it serves, because spdlog v2 calls it while
holding a mutex. A factory accepts a handler in `factory_options::error_handler` and ignores what it throws. To turn
reports off:

```cpp
jspdlog::factory_options factory;
factory.error_handler = [](const std::string &) {};
```

Example: [17_error_handler.cpp](example/17_error_handler.cpp).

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

[DESIGN.md](DESIGN.md) explains how jspdlog works inside spdlog, and why.

### Other spdlog loggers

Loggers that jspdlog does not wrap can write JSON lines too. An example is spdlog's default logger, which third-party
libraries often use. Install a `json_formatter` on their sinks:

```cpp
jspdlog::install_json_formatter(*spdlog::default_logger());   // spdlog v1
jspdlog::install_json_formatter(*spdlog::global_logger());    // spdlog v2
```

Their message is escaped into the message field, so the line is valid JSON whatever they log. Do not call
`set_pattern()` on a sink of a `json_logger`, because it replaces the formatter. Example:
[07_third_party.cpp](example/07_third_party.cpp).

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
  JSON. Examples: [02_rotating_file.cpp](example/02_rotating_file.cpp),
  [04_custom_sink.cpp](example/04_custom_sink.cpp).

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

[`make_async_logger`](#async-loggers) is the easy way. To build an async logger yourself, note that the two spdlog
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
Example: [05_async.cpp](example/05_async.cpp).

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

## Libraries and shared modules

Read this section if your program has shared libraries (DLLs) that log through the same sinks.

A `json_formatter` only accepts fields from lines that its own copy of jspdlog wrote. It recognizes them by a random
token. Each executable and shared library can have its own copy of jspdlog, and so its own token:

| Platform and build                                                           | One token for all modules             |
| ---------------------------------------------------------------------------- | ------------------------------------- |
| One executable with static libraries                                         | yes                                   |
| Linux and macOS shared libraries, default visibility                         | usually: the loader merges the static |
| Linux and macOS with `-fvisibility=hidden`, `-Bsymbolic` or a version script | no                                    |
| Windows DLLs                                                                 | no                                    |

The token travels inside a `json_logger`. So one rule makes every platform work:

> **The module that owns a sink creates the json_loggers and the error handlers for it. Other modules receive a
> `json_logger`, or `clone()` one. They never construct, `wrap()`, `install_json_formatter` or `error_handler` with a
> sink they do not own.**

```cpp
// works everywhere, because the token travels inside the logger
void storage::init(const jspdlog::json_logger &app)
{
    log_ = app.clone("storage");          // its own name, same sinks, same token
    log_.set_level(jspdlog::level::warn);  // the app's logger keeps its level
}
```

`clone(name)` creates a new `spdlog::logger` with `spdlog::logger::clone`. The clone starts with the same level, flush
level and error handler. It also keeps the original logger alive, including the worker thread of an async logger.

If a module breaks the rule, its lines are still valid JSON, but their fields end up inside the message:

| What a module does with a sink it does not own                 | What happens                                              |
| -------------------------------------------------------------- | --------------------------------------------------------- |
| `wrap(logger, keep_formatters)` and log                        | Its lines have the fields inside the message              |
| construct, `wrap(logger, options)` or `install_json_formatter` | The owner's lines have the fields inside the message      |
| `error_handler` with that sink as `error_report_options::sink` | The sink's formatter escapes each report into the message |

Debug builds report a line with another module's token, or from another jspdlog version, through `JSPDLOG_ASSERT`. All
modules of a process should use the same jspdlog version. Text logged through a plain spdlog logger can trigger the same
report if it starts with `jspdlog:` and has the shape of a payload. This is rare, but fuzzing code that logs its input
can find it. A fuzz build can define `JSPDLOG_ASSERT` to skip these two messages. Example:
[16_libraries.cpp](example/16_libraries.cpp).

## Guarantees and limits

Normally, a `json_formatter` writes a valid JSON object in UTF-8, whoever logged it. Custom serializers and `raw_json`
must provide valid values. With [`max_line_size`](#long-lines) set, a line fits unless its header, static fields,
truncated field and closing brace already exceed the limit. The limit excludes the line ending.

**Nesting.** One value can open at most 256 objects and arrays inside each other (`json_writer::MAX_DEPTH`). This stops a
deeply nested value, for example one parsed from untrusted input, from overflowing the stack. A deeper value fails like
a serializer that throws. In a braced list it becomes a placeholder, and `fields::set` and `with()` throw
`std::length_error`. The limit does not look inside `raw_json` or values written by `jspdlog/glaze.h`, because glaze
writes them itself.

**Text encoding.** Strings escaped by jspdlog are valid UTF-8. This covers keys, string values, messages, logger names,
level names, file and function names, and messages logged directly on the `spdlog::logger`. Invalid bytes are replaced
by U+FFFD, one for each invalid sequence, as the Unicode standard recommends. You cannot turn this off, because a line
must always be valid JSON. To keep bytes that are not text, encode them, for example with [`as_base64`](#bytes).
U+2028 and U+2029 are written as they are, which JSON allows.

These can still produce invalid or surprising output:

- sinks that write the raw message, and `set_pattern()` or `set_formatter()` on a sink (see
  [Working with spdlog](#working-with-spdlog))
- [duplicate keys](#duplicate-keys), which jspdlog checks only when `on_duplicate_key` is set
- bytes in `raw_json` that are not valid UTF-8, which jspdlog never checks
- a `std::multimap` value, which can write a key twice
- two different invalid keys that are replaced by the same text, written by a serializer, a map or a braced list
- a serializer that writes more or less than one value, which release builds do not check
- time points and timestamps outside the years 0000 to 9999, which are written as `null`
- a `long double` beyond the range of `double`, which many JSON parsers cannot read
- a sink shared by modules with their own copy of jspdlog. The line is still valid JSON, but the fields end up inside
  the message (see [Libraries and shared modules](#libraries-and-shared-modules)).

Keys in the options are always written exactly as given. A key that would need escaping is rejected when the formatter
is created.

## FAQ

**Which line ending does jspdlog use?** By default, `\n` on every platform, even where spdlog's own lines end in
`\r\n`. To get CR LF, set `opts.eol = "\r\n"`.

**How do I set the level from an environment variable?** Pass its name to `jspdlog::level_from_env`. It reads the
variable, also on MSVC where `std::getenv` warns, and gives it to `jspdlog::level_from_name`, which accepts `trace`,
`debug`, `info`, `warn`, `warning`, `err`, `error`, `critical` and `off`, in any case, on spdlog v1 and v2. For anything
else it returns an empty `std::optional`, so a typo keeps your default level instead of turning logging off.

```cpp
logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));
```

**Why is a key written twice?** A field of the call has the same key as a bound field, as another field of the call, or
as a key that the line writes itself, such as `message`. Rename the field, or bind it with `with()`, which merges. See
[Duplicate keys](#duplicate-keys).

**Why is my line cut short?** `max_line_size` is set, by you or in options you were given, and the line was longer.
See [Long lines](#long-lines).

**Is there thread-local context, like an MDC?** No, on purpose. Thread-local context is hidden global state, and it
gets lost when work moves to another thread or a coroutine. Pass a logger, or a child made with `with()`.

**Can I pretty-print the output?** No. Each line is one JSON object, which is what log pipelines expect.

## API at a glance

The full reference is in the Doxygen comments in the headers. No generated documentation is published. Everything is
in namespace `jspdlog`.

| Name                                                                                                                                 | Header            | Purpose                                                            | See                                                 |
| ------------------------------------------------------------------------------------------------------------------------------------ | ----------------- | ------------------------------------------------------------------ | --------------------------------------------------- |
| `json_logger`                                                                                                                        | `jspdlog.h`       | The logger: levels, `log`, `with`, `clone`, `at`                   | [Logging calls](#logging-calls)                     |
| `json_logger::wrap`, `keep_formatters`                                                                                               | `jspdlog.h`       | Wrap an existing `spdlog::logger`                                  | [Options belong to sinks](#options-belong-to-sinks) |
| `level`                                                                                                                              | `jspdlog.h`       | spdlog's level type of either version                              | [spdlog v1 and v2](#spdlog-v1-and-v2)               |
| `level_from_name`, `level_from_env`                                                                                                  | `jspdlog.h`       | A level from its name or an environment variable, empty if unknown | [FAQ](#faq)                                         |
| `fields`                                                                                                                             | `jspdlog.h`       | Typed keys and values, serialized when built                       | [Fields](#fields-and-child-loggers)                 |
| `raw_json`                                                                                                                           | `jspdlog.h`       | Pre-serialized JSON as a value                                     | [JSON libraries](#json-libraries)                   |
| `redacted`, `masked`                                                                                                                 | `jspdlog.h`       | Hide a sensitive value                                             | [Sensitive values](#sensitive-values)               |
| `as_hex`, `as_base64`                                                                                                                | `jspdlog.h`       | Bytes as a string                                                  | [Bytes](#bytes)                                     |
| `json_writer`, `serializer`, `jspdlog_serialize`                                                                                     | `jspdlog.h`       | The JSON form of your own types                                    | [Your own types](#your-own-types)                   |
| `json_options`                                                                                                                       | `jspdlog.h`       | The schema of a sink's lines                                       | [Configuring the output](#configuring-the-output)   |
| `timestamp_options`, `timestamp_format`                                                                                              | `jspdlog.h`       | The timestamp group of the options and its formats                 | [Configuring the output](#configuring-the-output)   |
| `source_options`, `exception_options`                                                                                                | `jspdlog.h`       | The call site and exception groups of the options                  | [Configuring the output](#configuring-the-output)   |
| `level_name_table`                                                                                                                   | `jspdlog.h`       | The type of `json_options::level_names`                            | [Configuring the output](#configuring-the-output)   |
| `presets::ecs`, `gcp`, `datadog`, `otel`                                                                                             | `presets.h`       | Filled `json_options` for common schemas                           | [Schema presets](#schema-presets)                   |
| `json_formatter`, `install_json_formatter`                                                                                           | `jspdlog.h`       | The formatter of a sink                                            | [Working with spdlog](#working-with-spdlog)         |
| `JSPDLOG_ASSERT`                                                                                                                     | `jspdlog.h`       | Report misuse your own way                                         | [Your own assert](#your-own-assert)                 |
| `reserved_keys`, `duplicate_key`, `terminate_on_duplicate_key`                                                                       | `jspdlog.h`       | Find keys a line writes twice                                      | [Duplicate keys](#duplicate-keys)                   |
| `call_site`, `located_logger`                                                                                                        | `jspdlog.h`       | Log for your caller                                                | [Call sites](#call-sites)                           |
| `call_fields`                                                                                                                        | `jspdlog.h`       | The fields parameter of a wrapper that forwards a braced list      | [Call sites](#call-sites)                           |
| `message_t`                                                                                                                          | `jspdlog.h`       | The message parameter of a wrapper that forwards a format string   | [Call sites](#call-sites)                           |
| `JSPDLOG_TRACE` ... `JSPDLOG_CRITICAL`, `JSPDLOG_LOG`, `JSPDLOG_ACTIVE_LEVEL`                                                        | `macros.h`        | Level macros                                                       | [Skipping work](#skipping-work-when-a-level-is-off) |
| `error_handler`, `error_report_options`                                                                                              | `error_handler.h` | Report logging errors as JSON                                      | [Errors](#errors-and-the-error-handler)             |
| `make_stdout_logger`, `make_stderr_logger`, `make_file_logger`, `make_rotating_file_logger`, `make_daily_file_logger`, `to_filename` | `factories.h`     | Common loggers                                                     | [Factories](#factories)                             |
| `make_async_logger`, `overflow_policy`                                                                                               | `factories.h`     | A logger with a worker thread of its own                           | [Async loggers](#async-loggers)                     |
| `factory_options`, `file_options`, `rotating_options`, `daily_options`, `async_options`                                              | `factories.h`     | Settings of the factories                                          | [Factories](#factories)                             |
| `trace_context`, `parse_traceparent`, `trace_keys`, `trace_fields`                                                                   | `trace.h`         | W3C trace context as fields                                        | [Trace context](#trace-context)                     |
| `presets::ecs_trace_fields`, `gcp_trace_fields`, `datadog_trace_fields`                                                              | `trace.h`         | Trace context under a schema's names                               | [Trace context](#trace-context)                     |
| `testing::capture_sink`, `make_capture_logger`, `stable_options`, `capture`                                                          | `testing.h`       | Keep lines for tests                                               | [Testing](#testing-your-logging)                    |
| `serializer<nlohmann::basic_json>`                                                                                                   | `nlohmann.h`      | nlohmann/json values                                               | [JSON libraries](#json-libraries)                   |
| `serializer<rapidjson::GenericValue>`                                                                                                | `rapidjson.h`     | RapidJSON values                                                   | [JSON libraries](#json-libraries)                   |
| `serializer<boost::json::value>`                                                                                                     | `boost_json.h`    | Boost.JSON values                                                  | [JSON libraries](#json-libraries)                   |
| `serializer` for glaze types                                                                                                         | `glaze.h`         | Types that glaze writes                                            | [JSON libraries](#json-libraries)                   |

## Versioning

From 1.0, [semantic versioning](https://semver.org/) covers:

- the C++ API in namespace `jspdlog` outside `detail`, including [lazy values](#skipping-work-when-a-level-is-off) in a
  braced list
- the public macros `JSPDLOG_VERSION*`, `JSPDLOG_SPDLOG_V2`, `JSPDLOG_ASSERT` and those of `jspdlog/macros.h`
- the JSON of a line written with default options, meaning its key names and their order

It does not cover `detail`, the `JSPDLOG_DETAIL_*` macros, or the internal format that `json_logger` passes to
`json_formatter`. The names of the [preset](#schema-presets) functions are stable. The keys they write follow the
current version of each schema. A change of keys is a minor release with a CHANGELOG entry.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for building, testing, code style and releases. [DESIGN.md](DESIGN.md) explains
how jspdlog works inside and why. To report a vulnerability, see [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE)
