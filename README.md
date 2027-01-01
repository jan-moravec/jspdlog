# jspdlog

[![CI](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/jan-moravec/jspdlog/actions/workflows/ci.yml)
[![Coverage](https://codecov.io/gh/jan-moravec/jspdlog/branch/main/graph/badge.svg)](https://codecov.io/gh/jan-moravec/jspdlog)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue.svg)
![Platforms](https://img.shields.io/badge/platforms-Linux%20%7C%20Windows%20%7C%20macOS-blue) [![License:
MIT](https://img.shields.io/github/license/jan-moravec/jspdlog.svg)](LICENSE)

jspdlog adds structured JSON logging to [spdlog](https://github.com/gabime/spdlog). Every log call writes one JSON
object on its own line, with typed fields that Elasticsearch, Datadog or `jq` can filter without a parser. Sinks, levels
and async logging still come from spdlog.

[Guide](docs/guide.md) | [Good logging](docs/best-practices.md) | [Configuration](docs/configuration.md) |
[Examples](example) | [Changelog](CHANGELOG.md)

```cpp
logger.info({"user_id", 42}, "hello {}", "world");
```

```json
{"timestamp":"2026-05-13T09:00:00.000+02:00","logger":"app","level":"info","process":1234,"thread":5678,"user_id":42,"message":"hello world"}
```

The latest release is 0.10.0. This page follows the main branch, so for a release read the README at its tag, such as
[0.10.0](https://github.com/jan-moravec/jspdlog/tree/v0.10.0#readme). Until 1.0, a release may change the API, and
[CHANGELOG.md](CHANGELOG.md) lists the breaking changes.

> [!NOTE]
> jspdlog is written with AI coding agents under the maintainer's direction, and every change is reviewed and tested
> before it is merged.

## Why jspdlog

I built jspdlog because I believe that structured logging, and JSON in particular, is the best way to log in a large
application: you can filter the lines, and you can follow one request or one user through all of them. I did not find a
C++ library that writes JSON and lets you add fields to a log call. I am also a fan of spdlog, so building on it was the
natural choice, and I want to use the result in my own projects.

A plain text line is written for people. To search it, a log tool needs a parser for each format, and the parser breaks
when someone rewords the message. A JSON line needs no parser. Numbers stay numbers, so you can filter on
`status >= 500` or chart a duration, and a field such as `request_id` joins the lines of one request across functions,
threads and services.

spdlog itself has no JSON output. You can set a pattern that looks like JSON, such as `{"message":"%v"}`, but spdlog
does not escape the message, so the first quote or line break in it breaks the line. Quill, another C++ logger, does
write JSON. It takes the field names from placeholders in the message and keeps context in thread-local storage. In
jspdlog the context belongs to a logger object that you pass on, so it is not lost when work moves to another thread or
a coroutine.

jspdlog does not bring its own sinks, and it does not pretty-print.

## Quick start

Add jspdlog to a CMake project:

```cmake
include(FetchContent)
FetchContent_Declare(jspdlog GIT_REPOSITORY https://github.com/jan-moravec/jspdlog.git GIT_TAG v0.10.0)
FetchContent_MakeAvailable(jspdlog)
target_link_libraries(my_app PRIVATE jspdlog::jspdlog)
```

Create a logger and use it:

```cpp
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
```

```text
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"message":"hello world"}
{"timestamp":"...","logger":"app","level":"warning","process":...,"thread":...,"queue_depth":42,"ok":true,"message":"slow path hit"}
{"timestamp":"...","logger":"app","level":"info","process":...,"thread":...,"request_id":"abc-123","message":"request started"}
```

## Install

You need C++17 with exceptions enabled, and spdlog 1.12 or newer, or spdlog v2. If your project has no spdlog, CMake
fetches one. CI tests GCC 11 to 14, Clang 15 to 23, AppleClang and MSVC.

Besides FetchContent, you can use `add_subdirectory`, `find_package` after `cmake --install`, the vcpkg port or the
Conan recipe in this repository, or copy [include/jspdlog](include/jspdlog) into your project. [Installing
jspdlog](docs/install.md) has the details.

The library is one header, [jspdlog.h](include/jspdlog/jspdlog.h). What needs more than spdlog's core, or is not for
everyone, is in an optional header next to it:

| Header                                                                                                                                                                         | Adds                                                                                                    |
| ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------ | ------------------------------------------------------------------------------------------------------- |
| [`factories.h`](include/jspdlog/factories.h)                                                                                                                                   | [Loggers for the console, files and async logging](docs/configuration.md#factories)                     |
| [`presets.h`](include/jspdlog/presets.h)                                                                                                                                       | [The field names of ECS, Google Cloud, Datadog and OpenTelemetry](docs/configuration.md#schema-presets) |
| [`macros.h`](include/jspdlog/macros.h)                                                                                                                                         | [Level macros that skip their arguments](docs/guide.md#skipping-work-when-a-level-is-off)               |
| [`error_handler.h`](include/jspdlog/error_handler.h)                                                                                                                           | [Logging errors as JSON](docs/errors-and-limits.md#the-json-error-handler)                              |
| [`testing.h`](include/jspdlog/testing.h)                                                                                                                                       | [A logger that keeps its lines for tests](docs/guide.md#testing-your-logging)                           |
| [`trace.h`](include/jspdlog/trace.h)                                                                                                                                           | [W3C trace context as fields](docs/integrations.md#trace-context)                                       |
| [`nlohmann.h`](include/jspdlog/nlohmann.h), [`rapidjson.h`](include/jspdlog/rapidjson.h), [`boost_json.h`](include/jspdlog/boost_json.h), [`glaze.h`](include/jspdlog/glaze.h) | [Values of these JSON libraries](docs/integrations.md#json-libraries)                                   |

## A short tour

Fields keep their type. A value can be a number, a boolean, a string, a container, a duration, an optional, a nested
object or [your own type](docs/guide.md#your-own-types).

```cpp
logger.info({"user_id", 42, "admin", false, "ratio", 0.25}, "login");
// {...,"user_id":42,"admin":false,"ratio":0.25,"message":"login"}
```

`with()` returns a child logger that adds its fields to every line. Bind the request ID once and pass the child on, and
you can find everything that happened to that request with one filter:

```cpp
void handle(const jspdlog::json_logger &logger, const request &req)
{
    const auto log = logger.with({"request_id", req.id, "user_id", req.user});
    log.info("request started");
    load_cart(log, req.cart_id); // its lines carry request_id and user_id too
}
```

An exception goes first in the call. Its type, its message and its nested causes become an object:

```cpp
try
{
    db.connect();
}
catch (const std::exception &ex)
{
    logger.error(ex, {"host", db.host}, "connect failed");
}
// {...,"level":"error","host":"db1",
//  "error":{"type":"std::runtime_error","message":"db1 refused the connection"},"message":"connect failed"}
```

If your log system expects certain field names, start from a preset:

```cpp
auto options = jspdlog::presets::ecs();
options.static_fields = {"ecs.version", "8.11.0", "service.name", "checkout"};
const auto logger = jspdlog::make_stdout_logger("app", options);
logger.info("ready");
// {"@timestamp":"...","log.logger":"app","log.level":"info",...,"service.name":"checkout","message":"ready"}
```

## Good to know

- Do not call `set_pattern()` on a logger or sink that jspdlog uses. It replaces the JSON formatter.
- Options belong to a sink, not to a logger. Two loggers on one sink
  [share its options](docs/integrations.md#options-belong-to-sinks).
- A field that repeats a key of the line is written twice, unless you
  [ask jspdlog to report it](docs/guide.md#duplicate-keys).
- Logging calls never throw, but C++ evaluates their arguments first, and [those can](docs/errors-and-limits.md).
- If your program has DLLs or shared libraries that log, read [the rule for modules](docs/shared-libraries.md) first.

## How it works

A `json_logger` holds an `spdlog::logger` and the bound fields. A call serializes its fields and the message into one
string, which spdlog passes to the sinks as an ordinary message. On each sink, a `json_formatter` recognizes that string
and writes the line around it, with the keys that the options of the sink ask for. Text from code that logs through
plain spdlog is escaped into the message field, so those lines are valid JSON too.

```text
logger.info({"k", 1}, "hi")
  ▼
spdlog::logger            levels, async queue, error handling
  ▼
json_formatter of a sink  {"timestamp":...,"logger":"app","level":"info",...,"k":1,"message":"hi"}
```

[DESIGN.md](DESIGN.md) explains the design and the reasons for it.

## Performance

With its default settings, a line takes about 75 to 115 nanoseconds more than spdlog's default text. At 10,000 lines per
second, that is about 0.1 percent of one CPU core. [Performance](docs/performance.md) has the full table.

## Reading the logs

`jq` is enough for a quick look. For more, I also write
[structured_log_viewer](https://github.com/jan-moravec/structured_log_viewer), a desktop application that opens JSON
Lines files, follows a file while it grows, and filters by field. It uses jspdlog for its own logs.

## Documentation

| Page                                           | Read it when                                                      |
| ---------------------------------------------- | ----------------------------------------------------------------- |
| [Guide](docs/guide.md)                         | you write log calls                                               |
| [Good logging](docs/best-practices.md)         | you wonder what to log, and how                                   |
| [Configuration](docs/configuration.md)         | you choose the field names, the files or an async logger          |
| [Installing](docs/install.md)                  | you need a CMake option, a certain spdlog, vcpkg or Conan         |
| [Integrations](docs/integrations.md)           | you use other spdlog loggers and sinks, tracing or a JSON library |
| [Errors and limits](docs/errors-and-limits.md) | you ask what happens when something fails                         |
| [Shared libraries](docs/shared-libraries.md)   | your program has DLLs or shared libraries that log                |
| [Performance](docs/performance.md)             | you want the numbers                                              |

The comments in the headers are the API reference, and [example/](example) has a small program for each topic.

Questions and bug reports are welcome in the [issues](https://github.com/jan-moravec/jspdlog/issues).
[CONTRIBUTING.md](CONTRIBUTING.md) explains how to build, test and change jspdlog, and [SECURITY.md](SECURITY.md) how to
report a vulnerability. From 1.0, releases follow [semantic versioning](docs/errors-and-limits.md#versioning).

jspdlog is available under the [MIT license](LICENSE).
