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
  Custom serializers and raw JSON must also produce valid output; see [Guarantees and limits](docs/errors-and-limits.md#guarantees-and-limits).
- **Fields keep their type.** Numbers stay numbers and booleans stay booleans. Optionals, enums, durations, time points,
  containers and your own types have a JSON form too.
- **No macros and no globals.** Loggers are plain objects, and the call site is recorded without a macro. Optional
  macros can skip evaluating the arguments when a level is off.
- **Ready for log pipelines.** One function call sets the field names of Elastic ECS, OpenTelemetry, Google Cloud
  Logging or Datadog. Long lines can be shortened to fit a size limit, subject to a minimum for required fields.
- **Logging never throws.** Logging calls are `noexcept`, so you can log in destructors and `catch` blocks.
- **Low overhead.** A line costs about a tenth of a microsecond more than plain spdlog text. See
  [Performance](docs/performance.md).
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

| Header                                                       | Adds                                                                                      | Needs besides the core header                  |
| ------------------------------------------------------------ | ----------------------------------------------------------------------------------------- | ---------------------------------------------- |
| [`jspdlog/factories.h`](include/jspdlog/factories.h)         | [Factories](docs/configuration.md#factories) for console, file and async loggers          | spdlog's stdout, file and async parts          |
| [`jspdlog/macros.h`](include/jspdlog/macros.h)               | [Level macros](docs/guide.md#skipping-work-when-a-level-is-off)                           | nothing                                        |
| [`jspdlog/presets.h`](include/jspdlog/presets.h)             | [Schema presets](docs/configuration.md#schema-presets)                                    | nothing                                        |
| [`jspdlog/error_handler.h`](include/jspdlog/error_handler.h) | An [error handler](docs/errors-and-limits.md#errors-and-the-error-handler) that logs JSON | nothing                                        |
| [`jspdlog/testing.h`](include/jspdlog/testing.h)             | A sink that [keeps lines for tests](docs/guide.md#testing-your-logging)                   | spdlog's `base_sink`                           |
| [`jspdlog/trace.h`](include/jspdlog/trace.h)                 | W3C [trace context](docs/integrations.md#trace-context) as fields                         | nothing                                        |
| [`jspdlog/nlohmann.h`](include/jspdlog/nlohmann.h)           | `nlohmann::json` as a [field value](docs/integrations.md#json-libraries)                  | nlohmann/json 3.10 or newer, which you provide |
| [`jspdlog/rapidjson.h`](include/jspdlog/rapidjson.h)         | `rapidjson::Value` as a [field value](docs/integrations.md#json-libraries)                | RapidJSON, which you provide                   |
| [`jspdlog/boost_json.h`](include/jspdlog/boost_json.h)       | `boost::json::value` as a [field value](docs/integrations.md#json-libraries)              | Boost.JSON 1.75 or newer                       |
| [`jspdlog/glaze.h`](include/jspdlog/glaze.h)                 | Types that glaze writes as [field values](docs/integrations.md#json-libraries)            | glaze and C++23, which you provide             |

Choose one way to add jspdlog to your project:

- **CMake FetchContent**, as in the [Quick start](#quick-start).
- **add_subdirectory(extern/jspdlog)**, then link `jspdlog::jspdlog`.
- **find_package(jspdlog CONFIG REQUIRED)** after `cmake --install`.
- **vcpkg or Conan**, from a checkout of this repository. See below.
- **Copy the directory** [include/jspdlog](include/jspdlog) into your project. On MSVC, compile with `/utf-8`.

See [docs/install.md](docs/install.md) for the details.

## Documentation

- [Guide](docs/guide.md)
- [Configuration](docs/configuration.md)
- [Installing](docs/install.md)
- [Integrations](docs/integrations.md)
- [Errors, guarantees and limits](docs/errors-and-limits.md)
- [Libraries and shared modules](docs/shared-libraries.md)
- [Performance](docs/performance.md)

## Versioning

From 1.0, [semantic versioning](https://semver.org/) covers:

- the C++ API in namespace `jspdlog` outside `detail`, including [lazy values](docs/guide.md#skipping-work-when-a-level-is-off) in a
  braced list
- the public macros `JSPDLOG_VERSION*`, `JSPDLOG_SPDLOG_V2`, `JSPDLOG_ASSERT` and those of `jspdlog/macros.h`
- the JSON of a line written with default options, meaning its key names and their order

It does not cover `detail`, the `JSPDLOG_DETAIL_*` macros, or the internal format that `json_logger` passes to
`json_formatter`. The names of the [preset](docs/configuration.md#schema-presets) functions are stable. The keys they write follow the
current version of each schema. A change of keys is a minor release with a CHANGELOG entry.

## Contributing

See [CONTRIBUTING.md](CONTRIBUTING.md) for building, testing, code style and releases. [DESIGN.md](DESIGN.md) explains
how jspdlog works inside and why. To report a vulnerability, see [SECURITY.md](SECURITY.md).

## License

[MIT](LICENSE)
