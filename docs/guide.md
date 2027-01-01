# Guide

How to write log calls with jspdlog.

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

Example: [01_console.cpp](../example/01_console.cpp).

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

- **Order.** A line holds the header fields, the sink's [static fields](configuration.md#static-fields), the fields of outer loggers,
  the fields of inner loggers, the fields of the call, the exception and the message, in this order. Keys stay in the
  order in which they were first added.
- **Braced lists defer serialization.** They hold references, and their values are serialized only when the line is
  processed. Argument expressions are still evaluated before the call. A list takes at most 16 pairs; for more, build a
  `fields` object, which is serialized as you build it.
- **Keys are written as given.** A `fields` object throws `std::invalid_argument` for a key that contains a quote, a
  backslash, a control character or invalid UTF-8. So do `with()` and `static_fields`, which use `fields`. A braced list
  cannot throw, so it escapes such a key instead. If key names come from data, put them in a map value, whose keys are
  always escaped.

Example: [03_fields.cpp](../example/03_fields.cpp).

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
throws, that sink drops the line and the [error handler](errors-and-limits.md#errors-and-the-error-handler) is called.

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

## Value types

Values keep their JSON type when they are nested. So
`std::map<std::string, std::optional<std::vector<int>>>` and `std::vector<jspdlog::fields>` work. The
[nesting limit](errors-and-limits.md#guarantees-and-limits) is 256 objects and arrays.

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

Example: [09_value_types.cpp](../example/09_value_types.cpp).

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

Examples: [14_exception_ptr.cpp](../example/14_exception_ptr.cpp), [11_presets.cpp](../example/11_presets.cpp).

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

Example: [10_lazy_values.cpp](../example/10_lazy_values.cpp).

## Level from the environment

Pass its name to `jspdlog::level_from_env`. It reads the
variable, also on MSVC where `std::getenv` warns, and gives it to `jspdlog::level_from_name`, which accepts `trace`,
`debug`, `info`, `warn`, `warning`, `err`, `error`, `critical` and `off`, in any case, on spdlog v1 and v2. For anything
else it returns an empty `std::optional`, so a typo keeps your default level instead of turning logging off.

```cpp
logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));
```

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

Example: [08_source_location.cpp](../example/08_source_location.cpp).

## Testing your logging

[`jspdlog/testing.h`](../include/jspdlog/testing.h) lets a test check what your code logs. `make_capture_logger` returns a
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

Example: [15_testing.cpp](../example/15_testing.cpp).
