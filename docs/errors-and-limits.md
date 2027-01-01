# Errors, guarantees and limits

What happens when something fails, and what jspdlog does not do.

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
`jspdlog::error_handler` writes JSON instead, and counts the errors. The [factories](configuration.md#factories) install one. For a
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

Example: [17_error_handler.cpp](../example/17_error_handler.cpp).

## Guarantees and limits

Normally, a `json_formatter` writes a valid JSON object in UTF-8, whoever logged it. Custom serializers and `raw_json`
must provide valid values. With [`max_line_size`](configuration.md#long-lines) set, a line fits unless its header, static fields,
truncated field and closing brace already exceed the limit. The limit excludes the line ending.

**Nesting.** One value can open at most 256 objects and arrays inside each other (`json_writer::MAX_DEPTH`). This stops a
deeply nested value, for example one parsed from untrusted input, from overflowing the stack. A deeper value fails like
a serializer that throws. In a braced list it becomes a placeholder, and `fields::set` and `with()` throw
`std::length_error`. The limit does not look inside `raw_json` or values written by `jspdlog/glaze.h`, because glaze
writes them itself.

**Text encoding.** Strings escaped by jspdlog are valid UTF-8. This covers keys, string values, messages, logger names,
level names, file and function names, and messages logged directly on the `spdlog::logger`. Invalid bytes are replaced
by U+FFFD, one for each invalid sequence, as the Unicode standard recommends. You cannot turn this off, because a line
must always be valid JSON. To keep bytes that are not text, encode them, for example with [`as_base64`](guide.md#bytes).
U+2028 and U+2029 are written as they are, which JSON allows.

These can still produce invalid or surprising output:

- sinks that write the raw message, and `set_pattern()` or `set_formatter()` on a sink (see
  [Working with spdlog](integrations.md#working-with-spdlog))
- [duplicate keys](guide.md#duplicate-keys), which jspdlog checks only when `on_duplicate_key` is set
- bytes in `raw_json` that are not valid UTF-8, which jspdlog never checks
- a `std::multimap` value, which can write a key twice
- two different invalid keys that are replaced by the same text, written by a serializer, a map or a braced list
- a serializer that writes more or less than one value, which release builds do not check
- time points and timestamps outside the years 0000 to 9999, which are written as `null`
- a `long double` beyond the range of `double`, which many JSON parsers cannot read
- a sink shared by modules with their own copy of jspdlog. The line is still valid JSON, but the fields end up inside
  the message (see [Libraries and shared modules](shared-libraries.md)).

Keys in the options are always written exactly as given. A key that would need escaping is rejected when the formatter
is created.

## Your own assert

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

## Thread-local context

No, on purpose. Thread-local context is hidden global state, and it
gets lost when work moves to another thread or a coroutine. Pass a logger, or a child made with `with()`.

## Pretty printing

No. Each line is one JSON object, which is what log pipelines expect.

## What the version number covers

From 1.0, [semantic versioning](https://semver.org/) covers:

- the C++ API in namespace `jspdlog` outside `detail`, including [lazy values](guide.md#skipping-work-when-a-level-is-off) in a
  braced list
- the public macros `JSPDLOG_VERSION*`, `JSPDLOG_SPDLOG_V2`, `JSPDLOG_ASSERT` and those of `jspdlog/macros.h`
- the JSON of a line written with default options, meaning its key names and their order

It does not cover `detail`, the `JSPDLOG_DETAIL_*` macros, or the internal format that `json_logger` passes to
`json_formatter`. The names of the [preset](configuration.md#schema-presets) functions are stable. The keys they write follow the
current version of each schema. A change of keys is a minor release with a CHANGELOG entry.
