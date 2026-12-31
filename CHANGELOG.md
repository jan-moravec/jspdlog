# Changelog

All notable changes to **jspdlog** are documented in this file. The format is
based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/) and this
project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Added

- `jspdlog::call_fields` is the type of the fields parameter of the logging calls. A wrapper that takes a
  `const call_fields &` forwards a braced list without serializing it when the level is off.

- `json_options::on_duplicate_key` is called when a line has a key twice, with the key, the logger name and the call
  site. It is empty by default. `terminate_on_duplicate_key` prints them and ends the program.

### Changed

- **Breaking:** debug builds do not stop on a repeated key any more, and `JSPDLOG_ASSERT` does not report one. Set
  `on_duplicate_key` instead. `testing::stable_options()` sets it to `terminate_on_duplicate_key`, so tests with a
  capture logger find repeated keys, now in release builds too.

- **Breaking:** a braced list with a single string, such as `info({"user_id"})`, does not compile, in every call form,
  also with double braces. The key used to become the message. Before C++20, a message after the list was dropped in
  release builds.

- Before C++20, a message that used none of its format arguments, such as `info("user_id", 42)`, ends with a note that
  says so. Release builds used to drop the arguments without a word.

- **Breaking:** `fields::insert` is now `fields::set`, and `fields::merge` is `fields::update`. Both replace the value
  of a key that exists, unlike the functions of the standard maps with the old names.

- **Breaking:** `json_logger::wrap` needs a second argument. `wrap(logger, options)` installs a `json_formatter` on
  every sink, and `wrap(logger, {})` one with the default options. `wrap(logger, jspdlog::keep_formatters)` installs
  nothing, as `wrap(logger)` did.

## [0.10.0] - 2026-12-21

### Added

- `jspdlog::to_filename` gives a path in the form that spdlog's file sinks take, for a sink that you create yourself.

- `jspdlog::level_from_env` reads a level from an environment variable. It uses `_dupenv_s` on MSVC, so it builds with
  warnings as errors.

- `jspdlog/testing.h` has `capture_sink::lines_with`, `value_of`, `keys_of` and `duplicate_keys`, to check single
  values and the keys of a line without a JSON library. `string_of` returns a string value decoded, and throws when the
  value is not a string.

- A `std::error_code` is an exception argument of every call form and of the macros, and a field value. It is written
  with `type`, `message`, `code` and `category`. `exception_options` has the new keys `code` and `category`.

- `jspdlog/rapidjson.h`, `jspdlog/boost_json.h` and `jspdlog/glaze.h` make the values of RapidJSON, Boost.JSON and glaze
  field values, as `jspdlog/nlohmann.h` does for nlohmann/json. The glaze header replaces the README recipe.

- With asserts on, json_writer reports a key inside an array, a value without a key inside an object, and end_array or
  end_object that closes the other kind. Before, such a custom serializer wrote invalid JSON without a warning.

- `std::nullopt` is a field value, written as `null`, like `nullptr` and `std::monostate`.

### Changed

- **Breaking:** the file factories take a `std::filesystem::path` instead of `spdlog::filename_t`. A string, a wide
  string or a path all work. On Windows with spdlog v1, a name that the ANSI code page cannot represent throws
  `spdlog::spdlog_ex` unless spdlog is built with `SPDLOG_WCHAR_FILENAMES`.

- **Breaking:** a `std::system_error` is written with `code` and `category` too, also as a nested cause. That includes
  `std::filesystem::filesystem_error` and `std::ios_base::failure`. The output of existing calls gets two more members.

- **Breaking:** the payload has version 3, because an exception can carry a code and a category.

- **Breaking:** a compile-time format string needs a replacement field for each argument, so `info("user_id", 42)` does
  not compile instead of dropping the 42. A string with explicit argument indexes or names is not checked this way.
  Before C++20 the check runs at run time through `JSPDLOG_ASSERT`.

- **Breaking:** objects and arrays nest at most 256 deep (`json_writer::MAX_DEPTH`). A deeper value fails like a
  serializer that throws.

- **Breaking:** `jspdlog/nlohmann.h` writes a value part by part instead of inserting its dump. Floating-point numbers
  are formatted as jspdlog formats its own.

- **Breaking:** `json_formatter` can no longer be copied. Use `clone`.

- **Breaking:** `masked(text, keep_last)` masks a text of `keep_last` characters or fewer completely. It used to write
  it whole.

- A `json_logger` passes spdlog its finished payload, so spdlog does not format it into a second buffer. A line costs 4
  to 7 percent less. With spdlog v1, a sink that throws something other than a `std::exception`, or an error handler
  that throws, reaches the handler once for a `json_logger` line instead of twice. With the spdlog v1 backtrace enabled,
  a line goes through spdlog's formatting as before, so an error while storing it still reaches the handler.

- A typical line costs about 20 to 30 percent less, and a line with a long ASCII message about half. Text is copied into
  the line in bulk instead of byte by byte, long runs of text with nothing to escape are checked eight bytes at a time,
  also between the line breaks of a stack trace, and the constant parts of the header are joined when the formatter is
  created.

### Fixed

- The `jspdlog_overhead` benchmark builds with spdlog v2, and the `bench` preset builds it. It compares lines with the
  same content. Its JSON-shaped spdlog pattern left out the thread id, and its case with two values wrote invalid JSON.
  It also measures a longer message and writing to a file.

- A level macro below `JSPDLOG_ACTIVE_LEVEL` type-checks its call through the same logger forms as a written call, so
  `JSPDLOG_DEBUG(std::ref(log), "x")` compiles when debug is removed, and a class derived from `json_logger` is checked
  against `json_logger::log`.

- With `jspdlog/glaze.h`, a reflected aggregate with an `operator()` is called as a lazy value instead of being written
  as an object.

- A null `char` pointer as a field key fails a `JSPDLOG_ASSERT` and is written as `"null"` instead of being undefined
  behavior.

- The error handler skips a report sink whose level filters errors out, and flushes the sink after each report, so a
  report survives a crash that follows it.

- Including jspdlog with `-Wundef` and no {fmt} defined no longer warns about `FMT_VERSION`.

- A level macro such as `JSPDLOG_INFO` keeps the temporaries in its logger argument, such as the holder in
  `holder{log}.logger()`, alive until the call returns. It used to log through a destroyed logger. An rvalue logger, as
  in `JSPDLOG_INFO(std::move(log), "x")`, is no longer moved from. A logger argument that contains a lambda does not
  compile before C++20.

- A `raw_json` of only white space is written as `null` instead of making the line invalid JSON.

- A deeply nested value no longer overflows the stack in a logging call.

- A discarded nlohmann/json value inside another value is written as `null` instead of making the line invalid.

- The installed CMake package accepts spdlog v2 and checks for spdlog 1.12 or newer itself, and the Conan package adds
  `/utf-8` on MSVC.

- The installed CMake package finds the headers when `CMAKE_INSTALL_INCLUDEDIR` is an absolute path.

- The headers build with GCC 14 under the project's warning flags. Before, `jspdlog.h` failed to compile with libstdc++
  14, and `error_handler.h` gave a false `-Wmaybe-uninitialized` warning.

- `jspdlog/glaze.h` escapes control characters, which glaze writes raw by default and which made the line invalid JSON.

- On MSVC, logging an nlohmann/json value without `jspdlog/nlohmann.h` compiled and wrote a placeholder. It now fails to
  compile with a message that names the header.

- raw JSON with line breaks, such as `dump(2)`, no longer splits the log line. Each CR and LF becomes a space.

- The timestamp cache is rebuilt after an exception while building it, instead of leaving a half-built prefix.

- `JSPDLOG_BUILD_FUZZERS=ON` without the tests or nlohmann/json is a CMake error instead of building nothing.

## [0.9.0] - 2026-12-04

### Changed

- Reorganized the README around common tasks, added requirements and a table of contents, and consolidated the guidance
  on duplicate keys. DESIGN.md explains the internals and design decisions.

- **Breaking:** CMake now fetches spdlog v1.17.0 when your project has no spdlog, instead of a commit from the
  unreleased v2.x branch. For v2, set `JSPDLOG_SPDLOG_GIT_TAG` to a commit; the README lists the one tested by CI.

- CMake now uses an `spdlog::spdlog` target added before jspdlog with `add_subdirectory`, rather than fetching a
  second copy and failing on the duplicate target.

- `parse_traceparent` reads the version 00 fields of a later-version header, as W3C Trace Context requires.

- **Breaking:** the level macros are in `jspdlog/macros.h`, the schema presets in `jspdlog/presets.h`, and
  `error_handler` and `error_report_options` in `jspdlog/error_handler.h`.

- **Breaking:** `json_logger::attach` is renamed to `json_logger::wrap`, and `adopt` is removed. Call
  `install_json_formatter`, then `wrap`.

- **Breaking:** call-site options are grouped under `json_options::source` and enabled with `source.enabled`.
  Exception keys are grouped under `json_options::exception`.

- **Breaking:** `hex_value_of` and `base64_value_of` are renamed to `hex_value` and `base64_value`.

- **Breaking:** `basic_message` is internal; `message_t` stays the message parameter type.

- **Breaking:** `presets::level_name_table` is `jspdlog::level_name_table`, the type of `json_options::level_names`.

- **Breaking:** `fields` throws `std::invalid_argument` for a key containing a quote, backslash, control character or
  invalid UTF-8, instead of escaping it. This also applies to `static_fields` when the field is inserted, rather than
  when the formatter is created. A braced list still escapes such keys.

- **Breaking:** timestamp settings are grouped under `json_options::timestamp`: `timestamp_key` becomes
  `timestamp.key`, `timestamp_style` becomes `timestamp.format` and `time_type` becomes `timestamp.time_type`.

- Logging calls, `flush`, `flush_on` and `set_level` are `noexcept`, on spdlog v1 and v2.

- If message formatting throws, the line retains its fields and exception, and the message becomes
  `"<jspdlog: message format threw: what()>"` instead of going to the error handler. Allocation failures still go to
  the error handler.

- **Breaking:** the class `error_handler`, which has `error_count()`, replaces `make_error_handler`.

- **Breaking:** `factory_options::error_handler`, an `spdlog::err_handler`, replaces `json_errors`.

- **Breaking:** `json_options::eol` is a `std::string` that defaults to `"\n"` on every platform, instead of following
  `SPDLOG_EOL`, which is `"\r\n"` on Windows. The presets and `testing::stable_options()` no longer set it.

- **Breaking:** `rotating_options` defaults to 10 MiB files and 5 retained files, and `make_rotating_file_logger` takes
  it as an optional argument.

- **Breaking:** `presets::datadog()` omits the thread field because Datadog's `logger.thread_name` expects a name, not
  jspdlog's numeric ID.

### Added

- `level_from_name`, which reads a level from its name in any case. It returns an empty `std::optional` for an unknown
  name.
- `make_file_logger` and `file_options`, for one file that is appended to or truncated.

### Fixed

- The headers compile after `<windows.h>` without `NOMINMAX`.

- An `error_handler` writing to a stream ends each report with one line feed, avoiding `\r\r\n` on Windows stderr.

### Removed

- **Breaking:** checked keys (`jspdlog::key`, `"..."_key`).
- **Breaking:** the macros `JSPDLOG_CONSTEVAL`, `JSPDLOG_FORMAT_CONSTEVAL`, `JSPDLOG_STD_FORMAT`,
  `JSPDLOG_HAS_RUNTIME_FORMAT` and `JSPDLOG_HAS_RTTI` are internal. To choose between `std::formatter` and
  `fmt::formatter`, test `SPDLOG_USE_STD_FORMAT`.

## [0.8.0] - 2026-12-01

A smaller and faster core: lines with per-call fields are 9 to 36 percent faster, the payload carries a version
byte, json_writer writes straight into spdlog's buffer, and settings that bought little are gone. New: a line size
limit for log pipelines that split or reject long lines.

### Added

- `json_options::max_line_size`: a longer line is cut to fit, stays valid JSON and carries the size it would have had.
- `json_options::static_fields`, written by the formatter of a sink in every line, third-party lines included.
- `json_logger::clone`, a logger with a name and level of its own on the same sinks.
- `jspdlog/testing.h`, a capture sink for tests of what your code logs.
- `redacted` and `masked` for sensitive values, `as_hex` and `as_base64` for bytes, and `std::filesystem::path` values.
- `make_daily_file_logger`, `factory_options` and `rotating_options::rotate_on_open`.
- `reserved_keys`, and a debug check for a payload of another module or jspdlog version.

### Changed

- **Breaking:** duplicate keys of a line are the caller's to avoid; `with()` still merges. Lines with fields of a call
  are 9 to 36 percent faster.
- **Breaking:** the exception of a call goes after the fields, and its error key is one more reserved key.
- **Breaking:** an option key that escaping would change makes the formatter throw.
- **Breaking:** factories take `json_options` before their own settings, and report errors as JSON by default.
- **Breaking:** the trace context is in the optional header `jspdlog/trace.h`.
- **Breaking:** `json_writer` writes to an `spdlog::memory_buf_t`.
- A value that throws while the line is written is replaced by a placeholder, and the line is kept.
- The README has a basic and an advanced part, and ROADMAP.md is gone.

### Removed

- **Breaking:** the UTF-8 policy and `JSPDLOG_ESCAPE_LINE_SEPARATORS`: invalid UTF-8 is always replaced, and U+2028 and
  U+2029 are written as they are.
- **Breaking:** builds without C++ exceptions or with `SPDLOG_NO_EXCEPTIONS`.

## [0.7.0] - 2026-11-28

- Only the formatter of a sink applies `json_options`, so one line follows one schema; `attach` wraps a logger whose
  sinks are set up already.
- Options that would write a key twice throw when a formatter is created.
- One message type for format strings and runtime strings; `call_site` and `at()` for functions that log for their
  caller.
- `std::exception_ptr` as the exception of a call, and a null `json_logger`.
- Lines are copied into spdlog's buffer in bulk, up to 40 percent faster.

## [0.6.1] - 2026-11-27

- Fixes for `std::byte` with {fmt} 10, calls below the level with spdlog v1's backtrace, header timestamps outside what
  RFC 3339 can write, and a crash on macOS when a process forks after unloading a library that logged.

## [0.6.0] - 2026-11-26

- `jspdlog/factories.h`: stdout, stderr, rotating file and asynchronous loggers without globals, the asynchronous one
  owning its worker.
- W3C trace context, bound under the names of OpenTelemetry, ECS, Google Cloud Logging and Datadog.
- `jspdlog/nlohmann.h` makes `nlohmann::json` a value type; README recipes for glaze and OpenTelemetry C++.
- A vcpkg port and a Conan recipe in the repository, and a release workflow that drafts the GitHub Release.

## [0.5.0] - 2026-11-26

- A `fields` object keeps its text in one buffer, and per-call values go straight into spdlog's buffer.
- `"name"_key`, a key checked at compile time that skips the escape scan.
- `make_error_handler` reports logging failures as JSON lines without calling back into spdlog.
- spdlog v1 built with `SPDLOG_USE_STD_FORMAT`, with C++20.

## [0.4.0] - 2026-11-25

- Exceptions with their causes, as values and as the first argument of every level.
- Schema presets for Elastic ECS, Google Cloud Logging, Datadog and OpenTelemetry, and the call site as flat fields.
- Invalid UTF-8 is replaced by U+FFFD.
- Level names, a numeric severity and four timestamp formats.

## [0.3.0] - 2026-11-24

- Field values cover most of JSON: optionals, enums, durations, time points, ranges, maps, tuples and variants.
- `jspdlog_serialize` and `serializer` for your own types, with no JSON library.
- Braced lists are serialized only when the line is written, and their values may be lazy callables.
- Optional `JSPDLOG_*` level macros, with `JSPDLOG_ACTIVE_LEVEL` to remove calls at compile time.

## [0.2.0] - 2026-11-23

First tagged version.

- `json_logger` writes one JSON object per line on top of spdlog v1.x (1.12 or newer) and v2.x, from a single header.
- Typed `fields` in insertion order, and child loggers with `with()`.
- `json_formatter` renders every line, and escapes a payload that `json_logger` did not write into the message, so
  every line is valid JSON whoever logged it.
- `json_options` to rename or omit the header fields, the call site without macros, and `install_json_formatter` for
  loggers jspdlog does not wrap.
- Fuzz targets and a benchmark program.

[0.10.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.10.0
[0.2.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.2.0
[0.3.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.3.0
[0.4.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.4.0
[0.5.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.5.0
[0.6.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.6.0
[0.6.1]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.6.1
[0.7.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.7.0
[0.8.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.8.0
[0.9.0]: https://github.com/jan-moravec/jspdlog/releases/tag/v0.9.0
[unreleased]: https://github.com/jan-moravec/jspdlog/compare/v0.10.0...HEAD
