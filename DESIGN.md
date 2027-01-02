# jspdlog design

This document explains how jspdlog works inside, and why it is built this way. It is for contributors, reviewers and
users who want to know what happens behind a logging call. To use the library, start with the [README](README.md), which
links the guides. To build, test or change it, read [CONTRIBUTING.md](CONTRIBUTING.md).

Nothing in this document is part of the public API. The payload format and everything in namespace `detail` can change
in any release.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=2 --minlevel=2 -->

- [Goals](#goals)
- [How a line is written](#how-a-line-is-written)
- [The payload](#the-payload)
- [The token](#the-token)
- [Options belong to the sink](#options-belong-to-the-sink)
- [Loggers and fields](#loggers-and-fields)
- [Values](#values)
- [Call sites without macros](#call-sites-without-macros)
- [Errors](#errors)
- [Line details](#line-details)
- [spdlog v1 and v2](#spdlog-v1-and-v2)
- [The headers](#the-headers)

<!-- mdformat-toc end -->

## Goals

jspdlog is structured JSON logging for C++, where context belongs to a logger object that you pass along. Go's `slog`,
zerolog and Serilog work this way. In C++, spdlog has no fields at all. Quill writes JSON with field names taken from
the format string, and keeps context in thread-local storage. Boost.Log attaches context to a scope or a thread.
jspdlog uses spdlog for sinks, levels and async logging, and adds the JSON encoding and the context model.

Principles:

1. **No macros required.** Every feature works through ordinary function calls, including the call site.
1. **No spdlog global state.** jspdlog does not use spdlog's registry, default logger or global thread pool. The
   payload token is a function-local static, initialized once per copy of the library.
1. **Context is explicit.** Inner code receives a logger and creates a child with more fields.
1. **Valid JSON output.** Messages that bypass jspdlog are escaped too. Raw JSON and custom serializers must supply
   valid values.
1. **Skip serialization when a level is off.** The level check comes first, except when spdlog v1 backtrace needs the
   call. C++ still evaluates arguments before the call.
1. **One core header, spdlog v1 and v2, C++17.** Anything that needs more goes into an optional header.
1. **No JSON library dependency.** `raw_json` and serializers connect jspdlog to a JSON library.

jspdlog does not aim to provide its own sinks, thread-local or global context (MDC), a logger registry, JSON parsing,
validation of `raw_json`, or pretty-printed output.

## How a line is written

```text
logger.info({"k", 1}, "hi")
  │  level check; if the level is off, return before anything is serialized
  │  jspdlog writes a payload with a token, a version, sizes, the fields ,"k":1, the exception section and "hi"
  ▼
spdlog::logger                   level check, error handling, async queue
  ▼
each sink's json_formatter       {"timestamp":...,"logger":"app","level":"info",...,"k":1,"message":"hi"}
                                  └── header fields, from the options ──┘ └── from the payload ──┘
```

1. **The call.** Every call form ends in `json_logger::dispatch_`. It first calls `processes_(level)`, which is
   `should_log`, plus on spdlog v1 a check whether the backtrace would store the call. If the answer is no, the call
   returns. A braced list of fields is a `call_fields`. That is an array of up to 16 references. Each reference
   holds a view of the key, a pointer to the value, and a function pointer that knows the value's type. Nothing is
   copied or serialized yet. That is why a disabled call costs almost nothing, and why the list has a fixed size.
1. **Into spdlog.** `emit_` serializes the fields, the exception and the message into one buffer and passes it to
   spdlog as a finished message, so spdlog does not format it into a second buffer. An async logger still copies it
   into its queue, as it does every message. `emit_` is kept out of line, so that the level check stays small enough to
   inline. If serializing throws, `emit_` logs the format string `"{}"` with a `deferred_payload` argument whose
   formatter rethrows the exception. So the failure reaches the logger's error handler through spdlog, as if spdlog had
   formatted the line. The spdlog v1 backtrace takes the same path with the finished payload, because spdlog v1 does not
   catch what storing a finished message for the backtrace throws.
1. **The payload.** What spdlog stores as the message is jspdlog's payload, described [below](#the-payload).
1. **The formatter.** Each sink's `json_formatter` writes the line. It writes `{`, the header fields that its options
   ask for, the call site and the static fields. Then it adds what it finds in the payload, and finally `}` and the line
   ending. The keys are quoted once, when the formatter is created. The level names and severity numbers are also
   prepared in advance.

Some messages do not come from a `json_logger`. Examples are `spdlog_logger()->info(...)`, `SPDLOG_INFO`, third-party
code and spdlog itself. Their text is not a valid payload, so the formatter escapes it whole into the message field.
The line is still valid JSON. Recognizing a payload requires the formatter's token; raw payloads must not be exposed
to untrusted parties.

## The payload

The payload is the text that a `json_logger` passes to spdlog:

| Part      | Size             | Content                                                                      |
| --------- | ---------------- | ---------------------------------------------------------------------------- |
| token     | 32 bytes         | `jspdlog:` and 24 random characters from a 64-character alphabet             |
| version   | 1 byte           | `PAYLOAD_VERSION`, currently `3`                                             |
| sizes     | 2 × 8 hex digits | the size of the fields and of the exception section                          |
| fields    | as given         | each field as `,"key":value`, already escaped                                |
| exception | as given         | type, message and optional code and category of the exception and each cause |
| message   | the rest         | the message as a quoted JSON string, or nothing for a line without a message |

- The sizes are first written as zeros. Once the fields and the exception are written, the real sizes replace the
  zeros. The payload is built in one pass. Each of those two sections can hold at most 2^32 - 1 bytes; a larger section
  throws `std::length_error`, which goes to the error handler.
- The exception section is not JSON. It holds two to four values per exception, outermost first, and at most eight
  causes (`MAX_EXCEPTION_DEPTH`). The type is a JSON string. The message is a JSON string, or `null` for a cause that is
  not a `std::exception`. After a message that is a string there can be a code, an integer that fits an `int`, with no
  plus sign, no leading zero and no negative zero, and then the category as a JSON string. The code and the category
  come together or not at all. A code starts with a digit or a minus sign, and everything else starts with a quote, so
  the reader always knows what comes next. The formatter turns it into an object, using the exception keys of its own
  options. That is why the exception has its own section and is not a field. Each sink can name its members differently.
- The message is escaped once, in the payload, however many sinks the logger has.
- `detail::parse_payload` checks the token, version, section sizes, leading field comma, exception section and message
  quotes. It is not a JSON validator. A payload that fails these checks is treated as foreign text and escaped into
  the message.
- Change `PAYLOAD_VERSION` whenever the layout changes. Some payloads have the form of a token and of the sizes, but a
  different version byte. They come from another jspdlog version, and debug builds report them.

## The token

`detail::process_token()` creates the token once and keeps it in a function-local static. It seeds `std::mt19937_64`
from `std::random_device`, the steady clock and the address of a local variable. The latter two also vary the seed when
`random_device` is deterministic, but uniqueness and secrecy are not guaranteed. Text from outside jspdlog is accepted
as a payload only if it starts with the token. Do not expose raw payloads to untrusted parties.

The static lives in an inline function. So every copy of the header that the linker does not merge has its own token.
A Windows DLL has its own copy. So does a Linux or macOS shared library built with hidden visibility, `-Bsymbolic` or a
version script. A formatter accepts fields only from payloads with its own token. Two such modules therefore need to
share a logger's token to exchange fields through a sink.

For this reason the token travels with the logger. `json_logger` stores the token in its context, and the formatter
that a `json_logger` constructor installs gets the same token. Copies, children and clones keep it. The
[rule for modules](docs/shared-libraries.md) depends on this. The module that owns a sink creates the loggers for it, and other modules receive one.
Debug builds report a payload that has a different token but is otherwise valid, because it means that a module broke
the rule.

## Options belong to the sink

The formatter writes the line, so the options belong to the formatter. Every line of a sink follows one set of
options, for header keys and exception keys alike, whoever logged it. If options belonged to loggers, two loggers could
write different schemas into one file, and no log pipeline could parse it.

The `json_logger` constructors install a formatter on every sink, because a program with one logger and one schema needs
exactly that. `wrap` takes either options, which it installs the same way, or `keep_formatters`, for programs that set
up each sink with its own schema. It has no form without either. Installing the default options would silently replace a
schema, and installing nothing would show the payload on a sink that has no `json_formatter`.

## Loggers and fields

A `json_logger` is two shared pointers. One points to the `spdlog::logger`. The other points to an immutable
`context_data`, which holds the bound fields and the token. Copying a logger copies the two pointers.

`with()` creates a new `context_data`. It contains the parent's fields merged with the new ones, and the parent does
not change. Bound contexts are immutable, though the underlying spdlog logger and its sinks have their own
thread-safety requirements.

`clone()` creates a new `spdlog::logger` with `spdlog::logger::clone`. It holds the new logger through an aliasing
shared pointer, which also owns the original logger. So a clone keeps the worker thread of an async logger alive.

A `fields` object serializes each value when it is set. All fields live in one `std::string`, and each field
starts with its comma. A small index stores the offset, size and key size of each field. The variadic constructor
reserves space for the index and estimates the text size, but large values can require additional allocations. Adding
the bound fields to a line is a single copy. A lookup scans the keys one by one, which is faster than a map for the few
keys a line usually has. Setting a key that already exists replaces its value in place, so keys keep the order of
their first insertion. If a value throws while it is being
written, a guard removes the half-written field, so the object stays as it was.

**Why the fields of a call are not merged into the line.** `with()` merges once, when the child is created. Checking the
fields of every call against the bound fields and the reserved keys would cost time on every line. Version 0.8.0 removed
that check, and lines with call fields became 9 to 36 percent faster. So a repeated key is now the caller's mistake.
`json_options::on_duplicate_key` can report it, using `detail::find_duplicate_key`. That check compares every key with
every earlier key, which takes quadratic time. That is why it is empty by default, and then costs one branch per line.
It is a function and not a setting to stop or not, so that a program in production can count or record the key. It
belongs to the options of the sink, because the reserved keys do too.

## Values

`detail::write_value` chooses the JSON form of a type at compile time, and the order of the checks matters. Booleans,
numbers, characters, C strings and jspdlog's own types come first, and cannot be changed. Next come the customization
points, which are `jspdlog::serializer` and a `jspdlog_serialize` found by argument-dependent lookup. The standard
library categories come last. So a user type that is also a range can choose its own form, and a serializer takes
priority over the forms for exceptions and strings.

A value in a braced list is lazy if it is a class that can be called with no arguments and has no JSON form of its
own. `call_fields` calls it when the logger accepts the call, and serializes the result.

`json_writer` writes into spdlog's buffer and inserts the commas itself. To do that, it counts the open objects and
arrays in every build. `JSPDLOG_ASSERT` uses that count to report a serializer that writes more or less than one
value. With the default `JSPDLOG_ASSERT`, only debug builds check this.

## Call sites without macros

`call_site` has a constructor whose default arguments are `__builtin_FILE()`, `__builtin_LINE()` and
`__builtin_FUNCTION()`. A default argument is evaluated where the function is called, so a defaulted `call_site`
records the caller. It is a constructor of a class that is not a template, for a reason. GCC evaluates these builtins
in the default argument of a function template where the template is written, not where it is called.

The logging functions take their message as `message_t<Args...>`. This is `basic_message`, with its template arguments
excluded from deduction. Its converting constructor has a defaulted `call_site` parameter. So when the string is
converted at the call, the call site is recorded too. The same constructor checks the format string at compile time.
That is why a wrapper that takes `message_t` keeps both features.

The level macros of `jspdlog/macros.h` evaluate the logger and the level once. They make the call only if the logger
would process that level, so the arguments are not evaluated when the level is off. Below `JSPDLOG_ACTIVE_LEVEL`, the
call is placed inside `if (false)`. It generates no code, but the compiler still checks it, so a removed call cannot
silently break.

## Errors

Logging calls are `noexcept`, and a failure should lose as little as possible.

- If a serializer or a lazy value throws, `call_fields::write_item_` catches the exception. It cuts the buffer back to
  where the value began, and writes a placeholder string with up to 256 bytes of `what()`. The exception of a call and
  the message are handled the same way.
- `std::bad_alloc` is passed on, because writing a placeholder would need memory too. The same goes for
  `std::length_error` for a part over 4 GiB. Both reach spdlog, which calls the logger's error handler and drops the
  line.
- spdlog v1 rethrows an exception of unknown type after it calls the error handler. So on v1, `emit_` and `flush`
  catch and discard whatever comes out. spdlog v2 does not rethrow.

`error_handler` never logs through spdlog, so a failing sink cannot make it call itself again. It uses its own
`std::mutex` to serialize reports. A report sent to a sink also takes that sink's locks, so the report sink must not
be a sink of the logger reporting the error. To write a report to a sink, it builds a payload
with the process token and passes the sink a log message. The sink's formatter then writes the report with the sink's
own options. To write a report to a stream, it formats the line with its own `json_formatter`. The error count is an
atomic outside the mutex, so reading it never waits for a report.

## Line details

**Timestamps.** The formatter writes RFC 3339 itself. It caches everything up to the fraction of a second, so most
lines only add the fraction. A second outside the years 0000 to 9999 is written as `null`.

**Process ID.** On POSIX, `getpid` is a system call, so the ID is cached. A `pthread_atfork` handler clears the cache in
a forked child. On macOS, such a handler would still run after `dlclose` unloaded its library, so there the ID is read
on every call. On Windows the call is cheap and is not cached.

**Long lines.** When a line is longer than `max_line_size`, the formatter cuts it back to the end of the static fields.
It then writes the truncated key, with the size the line would have had. The remaining space goes first to the message,
cut at a UTF-8 boundary if needed. Next comes the exception, whole or not at all. Last come the fields, in order, each
whole or not at all. The message comes first, because it is what a reader looks for first. This code runs only for long
lines, and is kept out of line.

## spdlog v1 and v2

`JSPDLOG_SPDLOG_V2` is 1 when spdlog's headers are v2, and every difference between the versions depends on it. The
differences are the level type, the name of the message's level member, the type of the line number in a source
location, async as a sink or as a logger type, the error handler of the async worker, and whether `log` can throw.
`jspdlog::level` is spdlog's level type of either version, so user code needs no version checks.

spdlog v1 with `SPDLOG_USE_STD_FORMAT` formats with `std::format`, which needs C++20. In that mode jspdlog provides a
`std::formatter` for its deferred payload instead of a `fmt::formatter`.

## The headers

The core header, `include/jspdlog/jspdlog.h`, needs only spdlog and {fmt}, and it holds everything that a logging call
needs. Anything that needs more spdlog headers or another library, or that only some programs use, goes into an
optional header next to it.

| Header            | Why it is separate                                                       |
| ----------------- | ------------------------------------------------------------------------ |
| `factories.h`     | It includes spdlog's console, file and async sinks.                      |
| `macros.h`        | The core header defines no logging macros, so using them is your choice. |
| `presets.h`       | Only programs that write a vendor's schema need it.                      |
| `error_handler.h` | Only programs that install it need it. `factories.h` includes it.        |
| `trace.h`         | Only programs with distributed tracing need it.                          |
| `testing.h`       | Only tests need it, and it includes spdlog's `base_sink`.                |
| `nlohmann.h`      | It needs nlohmann/json, which the user provides.                         |
| `rapidjson.h`     | It needs RapidJSON, which the user provides.                             |
| `boost_json.h`    | It needs Boost.JSON, which the user provides.                            |
| `glaze.h`         | It needs glaze and C++23, which the user provides.                       |

The code follows spdlog's naming, and every public type and function has a docstring. [AGENTS.md](AGENTS.md) holds the
comment and style rules. [CONTRIBUTING.md](CONTRIBUTING.md) describes the tests, fuzzers, sanitizers and benchmarks
that check all of the above.
