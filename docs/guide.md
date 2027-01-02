# Guide

Start with messages and fields, then use child loggers to carry context or capture logs in a test.

<!-- mdformat-toc start --slug=github --no-anchors --maxlevel=2 --minlevel=2 -->

- [Logging calls](#logging-calls)
- [Fields and child loggers](#fields-and-child-loggers)
- [Value types](#value-types)
- [Exceptions](#exceptions)
- [Skipping work when a level is off](#skipping-work-when-a-level-is-off)
- [Choosing the level](#choosing-the-level)
- [Call sites](#call-sites)
- [Testing your logging](#testing-your-logging)

<!-- mdformat-toc end -->

## Logging calls

Each level has its own function: `trace`, `debug`, `info`, `warn`, `error` and `critical`. You pass a message, fields,
or both, and an [exception](#exceptions) can come before them. `log` takes the level as its first argument.

```cpp
logger.info("loaded {} items", n);    // a format string with arguments
logger.info(text);                    // a string, written as it is
logger.info({"items", n});            // fields only, no message
logger.info({"items", n}, "loaded");  // fields and a message
logger.log(jspdlog::level::warn, "disk {}% full", pct);
```

With arguments, the message is a format string, checked at compile time when supported. Use `fmt::runtime(s)` for a
format string you only have at run time. If spdlog is built with `SPDLOG_USE_STD_FORMAT`, see the
[compile-time settings](integrations.md#compile-time-settings). Without arguments, the string is written as it is,
braces included. Pass a literal, a `std::string`, a `std::string_view`, a C string or a `char` buffer.

Some calls do not compile, because they would lose data or write something you did not mean:

- `info(42)`, since the message is always a string. Write `info({"value", 42})` to keep the number.
- `info("user_id", 42)`, since the format string has no `{}` for the 42. Before C++20 the compiler cannot check this.
  The line then ends with a note that says so, and debug builds stop.
- `info({"user_id"})`, since the key has no value.

Before C++20, a release build can miss a message that uses only some of its arguments, or that has escaped braces such
as `"{{id}} done"`. A format string with explicit indexes or names, such as `{0}`, is never checked for unused
arguments.

Example: [01_console.cpp](../example/01_console.cpp).

## Fields and child loggers

Fields are pairs of a key and a value. Pass them in the call as a braced list, or build a `jspdlog::fields` object if
you collect them on the way or use them more than once:

```cpp
logger.info({"user_id", 42, "admin", false, "ratio", 0.25, "name", "ada"}, "login");
// ...,"user_id":42,"admin":false,"ratio":0.25,"name":"ada","message":"login"}

jspdlog::fields order{"order_id", 17, "currency", "EUR"};
order.set("total", 12.5);
logger.info(order, "paid");
```

A braced list holds up to 16 pairs and only borrows its values. The logger serializes them when it accepts the call.
A `fields` object has no such limit and serializes each value when you set it. `set` replaces an existing value, and
`update` applies the fields from another object the same way.

`with()` returns a child logger that adds fields to every line it writes, and leaves the logger it came from as it was:

```cpp
void handle(const jspdlog::json_logger &log, const request &req)
{
    const auto req_log = log.with({"request_id", req.id, "user_id", req.user});
    req_log.info("started");
    process(req_log, req);  // every line inside carries request_id and user_id
}
```

Loggers are cheap to copy, and the logging calls are `const`, so pass them as `const jspdlog::json_logger &` or by
value. Copies and children share one `spdlog::logger`. That means `set_level` on a child changes its parent too. When a
part of your program needs its own name and level, call `clone("name")`. The clone keeps the sinks and the bound fields.

Several threads can use one logger, its copies and its children at the same time, as long as the sinks are thread-safe.
In spdlog, those are the ones that end in `_mt`.

A default-constructed `json_logger` is a null logger, which writes nothing, and so is one that you moved from. You can
keep one as a member and assign the real logger later. `if (log)` tells them apart.

The fields of a line come in a fixed order: the header, the [static fields](configuration.md#static-fields), what was
bound with `with()` from the outermost logger to the innermost, the fields of the call, the exception, and the message.

`fields` and `with()` require keys that can be written without escaping. A quote, backslash, control character or
invalid UTF-8 in a key causes `std::invalid_argument`. In a braced list passed to a logging call, jspdlog escapes
keys and replaces invalid UTF-8 instead. If a field name comes from input data, consider logging it as
[a value instead](best-practices.md#agree-on-names-and-types).

Example: [03_fields.cpp](../example/03_fields.cpp).

### Duplicate keys

A child logger can override a field from its parent. The new value replaces the old one without moving the key. But
fields passed to a logging call don't override bound fields. This writes `user` twice:

```cpp
const auto child = logger.with({"user", "ada"});
child.info({"user", "bob"}, "hi");
// ...,"user":"ada","user":"bob","message":"hi"}
```

The same happens if a call repeats a key in its braced list, or uses a key reserved by the sink's options, such as
`message`, `level` or a static field. A JSON parser may silently keep only one value.

The default [capture logger](#testing-your-logging) stops the test process on a duplicate top-level key. To detect
duplicates outside tests, set `on_duplicate_key` in the sink's options. Use `terminate_on_duplicate_key` to print the
key and call site and stop the process during development. In production, you can count the reports instead:

```cpp
jspdlog::json_options options;
options.on_duplicate_key = [](const jspdlog::duplicate_key &) { ++repeated_keys; };  // your std::atomic counter
```

The callback gets the first repeated key, the logger name and the call site, once per line per sink. It reports the
duplicate without removing either value. It runs while the sink is locked, so don't log to that sink from the
callback. The cost grows with the number of fields: with 2 fields a line takes about 1.2 times as many instructions,
with 8 fields twice as many, and with 16 fields 3.6 times.

If the keys come from elsewhere, compare them with `reserved_keys(options)` before you log:

```cpp
for (const std::string &key : jspdlog::reserved_keys(options))
{
    assert(!request_fields.contains(key));
}
```

The list leaves out the key of the exception, which is `error` by default, because only lines with an exception write
it.

## Value types

A value keeps its JSON type, also when it is nested. You can log a
`std::map<std::string, std::optional<std::vector<int>>>` without writing any code for it.

| C++ type                                                             | JSON                                                             |
| -------------------------------------------------------------------- | ---------------------------------------------------------------- |
| `std::string`, `std::string_view`, `char *`, `const char *`, `char`  | string; a null character pointer is `null`                       |
| `bool`, integers, `std::byte`                                        | `true` or `false`, number                                        |
| `float`, `double`, `long double`                                     | number; `2.0` keeps its `.0`; NaN and infinity are `null`        |
| `std::nullptr_t`, `std::nullopt_t`, `std::monostate`                 | `null`                                                           |
| `std::optional<T>`                                                   | the value, or `null`                                             |
| `std::variant`                                                       | the value it holds; `null` when valueless                        |
| enums                                                                | the name if {fmt} can format the enum, otherwise the number      |
| `std::filesystem::path`                                              | string in UTF-8                                                  |
| `std::chrono::duration`                                              | number of milliseconds                                           |
| `std::chrono::system_clock::time_point`                              | string in UTC, `"2026-11-23T08:00:00.123Z"`                      |
| ranges such as `vector`, `array`, `span`, `list`, `set` and C arrays | array                                                            |
| maps whose key converts to `std::string_view`                        | object, in the order of the map                                  |
| `std::pair`, `std::tuple`                                            | array                                                            |
| maps with other keys                                                 | array of `[key, value]` pairs                                    |
| `std::exception`, `std::exception_ptr`, `std::error_code`            | object, see [Exceptions](#exceptions)                            |
| `jspdlog::fields`                                                    | object                                                           |
| `jspdlog::raw_json{"..."}`                                           | the text as it is, [not checked](integrations.md#json-libraries) |
| your own types                                                       | what [you write](#your-own-types)                                |

Durations need a closer look. They are always milliseconds, so put that into the key, as in `elapsed_ms`.
`std::chrono::seconds` and `milliseconds` become integers. A type with finer ticks, such as `microseconds`, or a
floating-point duration becomes a number with a decimal point. So the JSON type depends on the C++ type, and not on the
value.

An enum can use its `fmt::formatter` or `format_as`, just as it does with {fmt}. Time points of clocks other than
`system_clock`, wide characters and pointers other than `char *` and `const char *` are not supported.

Example: [09_value_types.cpp](../example/09_value_types.cpp).

### Your own types

Write a function named `jspdlog_serialize` next to your type, in the same namespace:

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

The writer adds the commas. In an object, `member(k, v)` writes a key and a value, and `key(k)` only the key, for when
the value is an object or array that you open next. In an array, call `value(v)` for each element. The function has to
write exactly one value, which debug builds check.

If the type is not yours, specialize `jspdlog::serializer`. This also works for enums:

```cpp
template <>
struct jspdlog::serializer<QString>
{
    static void write(jspdlog::json_writer &w, const QString &s) { w.value(s.toStdString()); }
};
```

Put the specialization into a header that every source file includes before it logs the type. If one file misses it, the
program breaks the one definition rule, and the compiler says nothing. The same is true for `jspdlog_serialize`, which
is why it belongs next to the type.

Your form wins over the built-in one, also for a type that is a range or an exception. Only booleans, numbers,
characters, C strings and jspdlog's own types cannot be changed.

### Sensitive values

Wrap what must not end up in a log:

```cpp
logger.info({"email", jspdlog::redacted(email)}, "signed up");  // "email":"[redacted]"
logger.info({"card", jspdlog::masked(card, 4)}, "charged");      // "card":"************4242"
```

`redacted` never reads the value. `masked` replaces all characters except the last few with `*`, and masks a text that
is no longer than that completely. Any longer text shows its end, so choose the number well below the length of your
shortest secret. Both hide only the value that you wrap. If the message repeats it, it is there to read.

### Bytes

A range of bytes is an array of numbers by default. To write it as one string, use `as_hex(bytes)` or
`as_base64(bytes)`, which take any contiguous range of `std::byte`, `unsigned char` or `char`:

```cpp
logger.debug({"frame", jspdlog::as_hex(bytes)});     // "frame":"0a1bff"
logger.debug({"frame", jspdlog::as_base64(bytes)});  // "frame":"Chv/"
```

## Exceptions

Pass the exception first. Fields and a message can follow, as in any other call:

```cpp
try { db.connect(); }
catch (const std::exception &ex)
{
    logger.error(ex, {"host", host}, "connect failed");
}
// {...,"level":"error","host":"db1","error":{"type":"std::system_error","message":"connect: Connection refused","code":111,"category":"generic"},"message":"connect failed"}
```

The object contains the exception's dynamic type and message. For example, catching `std::exception` can still give
you `shop::payment_error`. The spelling can vary by compiler and standard library: libstdc++ includes `__cxx11` in
the name of `std::filesystem::filesystem_error`. Exceptions added with `std::throw_with_nested` appear under `cause`,
up to eight levels deep.

In a `catch (...)`, pass `std::current_exception()`. If what was thrown is not a `std::exception`, its type is `unknown`
and there is no message. An empty pointer gives `"error":null`.

```cpp
try { run(); }
catch (...) { logger.error(std::current_exception(), {"job", id}, "job failed"); }
```

A `std::error_code` works in the same place, without any exception around it:

```cpp
logger.warn(ec, {"peer", peer}, "accepting a client failed");
// ...,"peer":"10.0.0.7:5120","error":{"type":"std::error_code","message":"Connection reset by peer","code":104,"category":"system"},"message":"accepting a client failed"}
```

It always has a `code` and a `category`, and so does a `std::system_error` with the types derived from it, such as
`std::filesystem::filesystem_error`. Filter on these two, because the message depends on the system and the standard
library.

You can rename the key `error` and the members of the object in
[the options](configuration.md#configuring-the-output). An exception can also be an ordinary field value, as in
`{"reason", ex}`, and then always has the default names.

Without RTTI, the type is always `std::exception`, and neither causes nor codes of exceptions are written.

Examples: [14_exception_ptr.cpp](../example/14_exception_ptr.cpp), [11_presets.cpp](../example/11_presets.cpp).

## Skipping work when a level is off

If the logger filters out a call by level, jspdlog skips serialization. But C++ evaluates the arguments before the
logger can make that decision, so this runs `explain` every time:

```cpp
logger.debug({"id", q.id, "plan", explain(q)}, "planned");
```

Put the work into a lambda to defer it until the logger accepts the call:

```cpp
logger.debug({"id", q.id, "plan", [&] { return explain(q); }}, "planned");
```

The lambda runs once on the calling thread, even with an async logger or several sinks. A sink's own level can still
filter the line out afterward. You can capture by reference, but only pass the lambda in a braced list, not to a
`fields` object or `with()`. If it returns `masked(...)`, `as_hex(...)` or `as_base64(...)`, pass the wrapper an owning
temporary or refer to data outside the lambda. Don't return a wrapper that borrows a lambda-local variable:

```cpp
logger.debug({"frame", [&] { return jspdlog::as_hex(read_frame()); }});  // correct, the bytes are moved in
logger.debug({"frame", [&] { auto f = read_frame(); return jspdlog::as_hex(f); }});  // wrong, f no longer exists
```

If several statements only prepare something to log, put them behind `if (logger.should_log(jspdlog::level::debug))`.

### Level macros

`jspdlog/macros.h` has `JSPDLOG_TRACE`, `JSPDLOG_DEBUG`, `JSPDLOG_INFO`, `JSPDLOG_WARN`, `JSPDLOG_ERROR`,
`JSPDLOG_CRITICAL` and `JSPDLOG_LOG(logger, level, ...)`. Like the functions, they take fields and a message. They
evaluate the logger and level, but skip the other arguments when the logger filters out the call:

```cpp
JSPDLOG_DEBUG(logger, {"plan", explain(q)}, "planned {}", describe(q));
```

They can also remove calls at compile time. Define `JSPDLOG_ACTIVE_LEVEL`, and the macros below that level leave no code
behind, though the compiler still checks them:

```cmake
target_compile_definitions(app PRIVATE JSPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_INFO)
```

Only the macros read this setting, so source files with different values can be linked together. clang-tidy's
`cppcoreguidelines-avoid-do-while` reports the macros unless you set its `IgnoreMacros` option. Before C++20, the logger
argument cannot contain a lambda.

With spdlog v1's `enable_backtrace()`, calls below the logger's level are saved for `dump_backtrace()`. The macros
evaluate those calls' arguments, and lazy values run when the call is saved, not when the backtrace is dumped.

Example: [10_lazy_values.cpp](../example/10_lazy_values.cpp).

## Choosing the level

`set_level` takes a `jspdlog::level`. To read it from the environment, use `level_from_env`:

```cpp
logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));
```

It accepts `trace`, `debug`, `info`, `warn`, `warning`, `err`, `error`, `critical` and `off`, regardless of case.
Anything else returns an empty optional, so a typo keeps the default you chose.
`level_from_name` does the same for a string that you have from elsewhere, such as a configuration file.

## Call sites

Every call records its file, line and function, without a macro. To see them in the output, set `source.enabled` in the
options. The line then has `"source":{"file":"main.cpp","line":12,"function":"handle"}`.

A helper that logs for its caller would record its own line. Give it a `call_site` parameter with the default `{}`,
which records the place of the caller, and pass it on with `at()`:

```cpp
void audit(const jspdlog::json_logger &log, std::string_view what, jspdlog::call_site where = {})
{
    log.at(where).info({"what", what}, "audit");  // records the line of audit's caller
}
```

`at()` returns a `located_logger`, which has all the call forms and also works with the level macros. If the place comes
from another library, `call_site::of` accepts a `spdlog::source_loc`, a `std::source_location` (C++20), or an explicit
file, line and function. It doesn't copy the file and function strings. With an async logger, keep them alive until
the queued message has been processed.

### Wrappers that forward a message or fields

A helper with a format string takes it as a `jspdlog::message_t<Args...>`. The string is then checked at compile time as
in a direct call, and brings the caller's place along:

```cpp
template <typename... Args>
void audit(const jspdlog::json_logger &log, jspdlog::message_t<Args...> message, Args &&...args)
{
    log.warn({"audit", true}, message, std::forward<Args>(args)...);  // records the line of audit's caller
}

audit(logger, "{} items removed", n);
```

A helper with fields takes a `const jspdlog::call_fields &`. Unlike a `const jspdlog::fields &`, it keeps a braced list
lazy, so nothing is serialized when the level is off:

```cpp
void audit(const jspdlog::json_logger &log, const jspdlog::call_fields &f, jspdlog::call_site where = {})
{
    log.at(where).info(f, "audit");  // records the line of audit's caller
}

audit(logger, {"user", user, "removed", n});
```

Use `call_fields` for parameters only. It refers to the values of the call, so a variable of this type would point to
things that are gone. Keep fields in a `fields` object.

Example: [08_source_location.cpp](../example/08_source_location.cpp).

## Testing your logging

[`jspdlog/testing.h`](../include/jspdlog/testing.h) has a logger that keeps its lines in memory. Pass it to the code
under test, and compare:

```cpp
#include <jspdlog/testing.h>

TEST_CASE("checkout logs the order id")
{
    auto [log, sink] = jspdlog::testing::make_capture_logger();
    checkout(log, order{42});
    CHECK(sink->last() == R"({"logger":"test","level":"info","order_id":42,"message":"checked out"})");
}
```

You can compare whole lines because the default options of this logger, `testing::stable_options()`, leave out the
timestamp, the process and the thread. They also end the program when a line [has a key twice](#duplicate-keys). If a
test needs such a line, clear `on_duplicate_key` and look at `duplicate_keys(line)`. The logger writes all levels, and
`make_capture_logger` takes a name and your own options if you need them.

`last()` returns the newest line, `lines()` all of them, and `lines_with("checked out")` those with exactly that
message. For a schema with another message key, pass it as the second argument. `clear()` starts over. You can call all
of these while other threads log.

To look at one value and not at the whole line, you do not need a JSON library:

```cpp
jspdlog::testing::value_of(line, "order_id");  // the JSON text, 42
jspdlog::testing::string_of(line, "message");  // a string, decoded: checked out
jspdlog::testing::keys_of(line);               // the keys, in order
```

They look at the top level of the object only. For a nested value, pass the object that `value_of` returned, as in
`string_of(*value_of(line, "source"), "file")`. Text that is not a JSON object throws `std::invalid_argument`, and so
does `string_of` for a value that is not a string.

Example: [15_testing.cpp](../example/15_testing.cpp).
