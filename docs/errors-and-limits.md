# Errors and limits

What happens when something goes wrong, and what jspdlog promises.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=2 --minlevel=2 -->

- [Logging never throws](#logging-never-throws)
- [The JSON error handler](#the-json-error-handler)
- [What a line guarantees](#what-a-line-guarantees)
- [Your own assert](#your-own-assert)
- [What jspdlog leaves out](#what-jspdlog-leaves-out)
- [Versioning](#versioning)

<!-- mdformat-toc end -->

## Logging never throws

All logging calls are `noexcept`, and so are `flush()`, `flush_on()` and `set_level()`. You can log in a destructor or
in a `catch` block. When a part of a line fails, jspdlog writes the rest and puts a placeholder in its place. Only if
the line cannot be written at all does the error go to the error handler of the logger:

| What fails                                           | What happens                                               |
| ---------------------------------------------------- | ---------------------------------------------------------- |
| a serializer or a lazy value                         | the value is `"<jspdlog: serializer threw: what()>"`       |
| writing the exception of a call                      | its type is `"<jspdlog: exception writer threw>"`          |
| formatting the message                               | the message is `"<jspdlog: message format threw: what()>"` |
| a sink, a flush or the async queue                   | the error handler is called                                |
| memory runs out, or a part of the line exceeds 4 GiB | the error handler is called, and the line is lost          |

Constructors, `with()`, `clone()`, `fields` and the factories can throw.

So can the arguments of a call, because C++ evaluates them before the call begins. That is `compute()` in
`info("{}", compute())`, and also a `fields` object that you build there. In a destructor, log with a braced list, which
only refers to its values.

A few rare cases end the process: a key of your own type whose conversion to `std::string_view` throws, a
`pthread_cancel` that takes effect inside a logging call, and, on an async logger of spdlog v1, a sink that throws
something other than a `std::exception`. An error handler of your own that throws does that too on such a logger, unless
a factory installed it.

## The JSON error handler

By default, spdlog prints errors as plain text to stderr. `jspdlog::error_handler` prints a JSON line and counts them.
The [factories](configuration.md#factories) install one. For other loggers, do it yourself:

```cpp
#include <jspdlog/error_handler.h>

const jspdlog::error_handler errors(logger.name());
logger.spdlog_logger()->set_error_handler(errors);
// {"timestamp":"...","logger":"app","level":"error","dropped":3,"message":"Failed writing to file ..."}
if (errors.error_count() > 0) { /* ... */ }
```

When a disk is full, every line fails, so the handler writes at most one report per second. The next report has the
number of those it skipped under `dropped`. `error_count()` counts all of them. It does not count placeholders or the
lines that an async overflow policy drops, so a count of 0 does not prove that nothing was lost.

`error_report_options` changes the interval (`min_interval`), the name `dropped` (`dropped_key`) and the format of the
line (`format`). It can also send the reports to another stream, or to a sink, whose own options then apply. That sink
must not be one of the failing logger. With `stream = nullptr` the handler only counts. Copies share one count, so you
can use one handler for several loggers.

If you write your own handler, it must not throw, and it must not log through the logger it serves, because spdlog v2
calls it while holding a lock. Pass it to a factory in `factory_options::error_handler`. This one turns reports off:

```cpp
jspdlog::factory_options factory;
factory.error_handler = [](const std::string &) {};
```

The handler belongs to the `spdlog::logger`, so all copies and children use it. Errors in the worker of a spdlog v2
`async_sink` go to the handler in its config, `custom_err_handler`, instead. After some errors, spdlog v1 also skips the
remaining sinks for that line: when a sink throws something other than a `std::exception`, or the handler itself throws.

Example: [17_error_handler.cpp](../example/17_error_handler.cpp).

## What a line guarantees

A `json_formatter` writes one valid JSON object in UTF-8 for each message, whoever logged it. Invalid bytes in keys,
values, messages and names are replaced by U+FFFD, and you cannot turn that off. If you need to keep bytes that are not
text, write them with [`as_base64`](guide.md#bytes). U+2028 and U+2029 are written as they are, which JSON allows.

You can still get bad or surprising output in these cases:

- `raw_json` that is not valid JSON or UTF-8, or a serializer that does not write exactly one value
- [duplicate keys](guide.md#duplicate-keys), also from a `std::multimap`, or from two invalid keys that look the same
  once their bytes are replaced
- a sink [without a `json_formatter`](integrations.md#working-with-spdlog), or one shared by
  [modules that break the rule](shared-libraries.md), where the fields end up inside the message
- a `long double` beyond the range of `double`, which many parsers cannot read

Times outside the years 0000 to 9999 are written as `null`. One value can have at most 256 objects and arrays inside
each other, so that a deeply nested value from untrusted input cannot overflow the stack. A deeper one fails like a
serializer that throws, and `fields::set` and `with()` throw `std::length_error` for it. The limit does not look inside
`raw_json` or values that glaze writes.

With the old string ABI of libstdc++, `std::ios_base::failure` has no `code` and `category`, because there it does not
derive from `std::system_error`.

## Your own assert

Debug builds check how jspdlog is used: whether a serializer writes exactly one value, whether a key is a null pointer,
and before C++20 whether a message has a `{}` for each argument. They call `JSPDLOG_ASSERT`, which is `assert` by
default. To keep the checks in release builds, define your own before you include jspdlog:

```cpp
void report_misuse(const char *what);  // your function; it must not log through the sink that writes the line

#define JSPDLOG_ASSERT(cond, msg) ((cond) ? void() : report_misuse(msg))
#include <jspdlog/jspdlog.h>
```

Define it, and `NDEBUG`, the same way in every source file, because inline functions use it. Otherwise the program
breaks the one definition rule.

Two of the reports depend on the text that was logged and not on your program: a line with the [token of another
module](shared-libraries.md), and one of another jspdlog version. Text that someone logs through a plain
`spdlog::logger` can look like that by chance, and fuzzing will find it. So a function that runs in production should
count these two and not abort. Both messages start with `jspdlog: a payload`.

## What jspdlog leaves out

There is no thread-local context like an MDC. Such context is hidden state, and it is lost when work moves to another
thread or a coroutine. Pass a logger instead. There is no pretty-printing either, because log pipelines expect one
object on each line.

## Versioning

Until 1.0, a minor version can change the API. From 1.0, [semantic versioning](https://semver.org/) covers the C++ API
in namespace `jspdlog` outside `detail`, the public macros, which are `JSPDLOG_VERSION*`, `JSPDLOG_SPDLOG_V2`,
`JSPDLOG_ASSERT` and those of `jspdlog/macros.h`, and the keys and their order in a line with the default options.

It does not cover `detail`, the `JSPDLOG_DETAIL_*` macros, or the text that a `json_logger` passes to the formatter. The
names of the [presets](configuration.md#schema-presets) are stable, but the keys they write follow each schema. A change
of those keys is a minor release with an entry in the [changelog](../CHANGELOG.md).
