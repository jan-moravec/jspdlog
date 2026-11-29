# jspdlog roadmap

Status: draft for discussion, 2026-11-21.

## 1. What jspdlog is

**Structured JSON logging for C++ with explicit, composable context, built
on spdlog's sinks.** In other ecosystems this design is standard: Go's
`slog` (`logger.With(...)` plus a JSON handler), zerolog, Serilog's
`ForContext`. Among maintained C++ libraries nothing combines:

| Requirement                  | Why it rules out most C++ loggers                                                                          |
| ---------------------------- | ---------------------------------------------------------------------------------------------------------- |
| No macros needed             | glog, Abseil, plog, Boost.Log, log4cxx and Quill's JSON mode are macro-first.                              |
| No global singletons         | Registries, global backends and logger hierarchies (Quill, Boost.Log core, log4cxx).                       |
| JSON lines with typed fields | spdlog, glog and plog are text-only.                                                                       |
| Inner code adds context      | Usually done with thread-local MDC, which is hidden global state and breaks across threads and coroutines. |

spdlog already meets the first two when you construct `spdlog::logger`
yourself and avoid its registry, and it provides the sinks (rotating, daily,
syslog, Windows event log, async). jspdlog adds the JSON encoding and the
context model on top.

## 2. Design principles

These decide every feature below.

1. **No macros required.** Every feature, including source location, works
   through ordinary function calls. Macros may exist only as optional sugar.
1. **No global state.** jspdlog never uses spdlog's registry, default logger
   or global thread pool, and has no mutable static variables of its own. Everything
   hangs off a logger object that the application owns.
1. **Context is explicit.** Inner code receives a logger and derives a child
   with more fields. There is no thread-local MDC.
1. **Every line is valid JSON**, whatever is passed in, including messages
   that reach the underlying spdlog logger without going through jspdlog.
1. **Nothing happens when a level is off.** Level checks come before any
   formatting or serialization.
1. **Single header, spdlog v1.x (>= 1.12) and v2.x, C++17 baseline.** C++20
   may improve ergonomics but must not be required. What needs more spdlog
   headers or another library goes into an optional header next to the core.
1. **No JSON library dependency.** `raw_json` is the bridge to one.

## 3. Where we are (0.7.0)

The header ([include/jspdlog/jspdlog.h](include/jspdlog/jspdlog.h))
provides `json_logger` (a message, fields or both per level and through
`log(level, ...)`, each also with an exception first),
child loggers with `with()`, `adopt`, `attach`, `json_options` (rename or omit header
fields, message key, call site, UTC, eol), typed `jspdlog::fields` with
nesting and `raw_json`. Field values also cover optionals, enums, durations,
time points, ranges, maps, tuples and variants, with a customization point
(`jspdlog_serialize`, `serializer`). A braced list passed to a logging call is
serialized only when the line is written, a value in it may be a lazy
callable, and optional `JSPDLOG_*` macros skip the arguments of a call whose
level is off. It works with spdlog 1.12 to 1.17 and v2.x from one header; the
only differences it handles are listed in section 8.

A `json_formatter` renders every line from the spdlog message. `json_logger`
passes it a payload with a process-wide token, the fields and the escaped
message; any other payload is escaped into the message key, so every line is
valid JSON whoever logged it. The payload holds the exception of a call apart
from the fields, because its keys are those of the sink.
`install_json_formatter` extends that to loggers and sinks jspdlog does not
wrap. Structural limits that remain:

- Options belong to each sink's formatter; a logger created with options
  installs them on its sinks, replacing what was there. `attach` wraps without
  installing.

Strings are valid UTF-8: invalid bytes become U+FFFD. Since 0.4.0 level
names can be replaced and a numeric severity added, and the timestamp has four
formats. The fuzz oracles parse every line. An exception is a value, and every
level takes one as its first argument and writes it with its causes under
`json_options::error_key`. The call site can be written as three fields of the
line, and `jspdlog::presets` fills `json_options` for Elastic ECS, Google Cloud
Logging, Datadog and the OpenTelemetry log data model.

Since 0.5.0 a `fields` object keeps the text of its fields in one buffer, and
`json_logger` writes per-call values straight into spdlog's buffer, so a line
with fields costs fewer allocations and copies. A key written as `"name"_key`
is checked at compile time and skips the escape scan.
`jspdlog::make_error_handler` reports logging failures as a JSON line without
calling back into spdlog, which cannot deadlock spdlog v2's error mutex.
spdlog v1 built with `SPDLOG_USE_STD_FORMAT` works with C++20.

Since 0.6.0 the optional header `jspdlog/factories.h` makes stdout, stderr,
rotating file and asynchronous loggers without globals, the asynchronous one
owning its worker. The core header parses a W3C `traceparent` and binds the
trace context under the names of OpenTelemetry, ECS, Google Cloud Logging and
Datadog. `jspdlog/nlohmann.h` makes `nlohmann::json` a value type. The
repository holds a vcpkg port and a Conan recipe, not yet submitted to their
registries, and a pushed version tag drafts the GitHub Release.

0.6.1 fixes `std::byte` with {fmt} 10 and newer, calls below the level that
spdlog v1's backtrace missed, header timestamps outside what RFC 3339 can
write, and a crash on macOS when a process forks after unloading a library
that logged.

Since 0.7.0 only the formatter of a sink applies `json_options`, so one line
follows one set of them, exceptions included, and `attach` wraps a logger
whose sinks are set up already. One message type takes format strings and
runtime strings. A function that logs for its caller passes a `call_site` to
`at()`, every exception form takes a `std::exception_ptr`, and a
default-constructed or moved-from `json_logger` writes nothing.

## 4. Architecture decision: custom `spdlog::formatter` (proposed for 0.2)

The proof of concept on the
[poc/formatter branch](https://github.com/jan-moravec/jspdlog/tree/poc/formatter/poc/formatter)
implements the proposed design. Evidence:

| Question                                     | Result                                                                                                                                                                                      |
| -------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| Valid JSON for messages that bypass jspdlog? | Yes. Plain payloads become an escaped `"message"`. The current header produces a broken line in the same test.                                                                              |
| Injection by a crafted message?              | No. In the PoC, jspdlog payloads carry a random 16-byte token per logger, shared only with that logger's formatter; anything else is escaped. 0.2 uses one process-wide token (decision 6). |
| Async (v1 `async_logger`, v2 `async_sink`)?  | Yes. Token and fields travel in the copied payload.                                                                                                                                         |
| Source location without macros?              | Yes. `__builtin_FILE/LINE/FUNCTION` as default arguments in C++17 (GCC, Clang, MSVC); consteval format-string wrapper in C++20. Tested on MSVC with C++17 and C++20.                        |
| spdlog v1 and v2 from one header?            | Yes. Tested with 1.12.0 (C++20), 1.17.0 and v2.x (C++17).                                                                                                                                   |
| Performance                                  | Equal or slightly better (see below).                                                                                                                                                       |

Benchmark: Windows, MSVC Release, single thread. The sink formats every
message and discards it, so the numbers are ns/message for serialization plus
formatting, with no I/O.

| Path                                             | spdlog 1.17 | spdlog v2.x |
| ------------------------------------------------ | ----------: | ----------: |
| spdlog plain-text pattern (reference)            |         220 |         228 |
| current header, message only                     |         219 |         211 |
| current header, bound + 2 per-call props         |         416 |         386 |
| formatter PoC, message only                      |         189 |         219 |
| formatter PoC, bound + 2 per-call props          |         390 |         379 |
| formatter PoC with source location, message only |         299 |         315 |

Source location currently costs about 100 ns, mostly from escaping the full
path on every line. Since 0.2 the formatter emits the base name only. It does
not cache the escaped form, because a `filename` pointer may be reused for
other text.

**Decision:** adopt the formatter design for 0.2. The public API keeps its
shape (`json_logger`, a typed field set, `raw_json`, one options struct), with
the renames listed in section 9.

## 5. Milestones

Each milestone is tagged `v0.N.0` when it is complete. The API may break
between minor versions until `v1.0.0`.

### 0.1.0: baseline

- [x] API with construction-time `json_options`.
- [x] spdlog v1.x (>= 1.12) and v2.x support, CI legs for both.
- [x] UTC timestamps end in `Z`.
- [x] Proof of concept for the formatter design (branch `poc/formatter`).
- [x] Logger name read from each message, so shared sinks and
  `spdlog::logger::clone()` keep the right names; loggers with different
  options can share a sink and still write valid JSON.
- [x] Logging calls don't throw: formatting errors go to spdlog's error
  handler.
- [x] README section "Working with spdlog": sinks, error handler, registry,
  default logger and compile-time settings.
- [x] Strict warnings (warnings as errors) for tests and examples on MSVC, GCC
  and Clang.
- [x] Doxygen comments in the header, checked in pre-commit.
- [x] Tooling: presets with TSan, Clang 23 CI, zizmor, yamllint, ruff,
  Scorecard, `AGENTS.md`.
- [x] CI green on the full matrix.

### 0.2.0: formatter core (breaking)

- [x] `json_formatter : spdlog::formatter` renders the header from `log_msg`;
  the pinned pattern goes away.
- [x] One immutable, process-wide payload token, generated once at startup.
  Payloads without it are escaped into the message key. Wrapping the same
  spdlog logger twice keeps working.
- [x] `install_json_formatter(spdlog::logger&)` gives JSON output for loggers
  jspdlog doesn't wrap. Documented pattern: install it on the default (v1) or
  global (v2) logger so that third-party spdlog output, `dup_filter_sink`'s
  "Skipped" line and v1 backtrace markers become valid JSON too. A sink
  overload covers sinks added later.
- [x] Sinks that write the raw message (`callback_sink`, `mongo_sink`,
  `kafka_sink`, syslog and systemd without formatting): a documented route
  per sink, no stripping helper (decision 8).
- [x] Source location without macros (C++17 builtins as default arguments).
  The call site is always captured; it is written only when `source_key` is
  set (**off by default**), as `"source":{"file","line","function"}` with the
  file's base name.
- [x] `message_key` option.
- [x] Renames: `json_properties` → `jspdlog::fields`, `with_properties()` →
  `with()`, `properties()` → `context()`.
- [x] `fields` keep **insertion order**, stored flat (vector of pre-serialized
  `,"k":v` entries); a replaced key keeps its position. Lines read outer
  context, inner context, per-call fields, message. *Breaking: today's output
  is sorted by key.*
- [x] Child loggers share an immutable, pre-serialized context through a
  `shared_ptr` instead of copying it.
- [x] Single options struct for the formatter and the logger.
- [x] Fuzzing infrastructure and targets 1 to 4 and 6 (section 6), with a CI
  fuzz job, plus a benchmark program that CI runs and reports without gating.
- [x] `info(value)` accepts runtime strings only (`std::string`,
  `std::string_view`, `const char*`, writable `char` buffers); string literals still go to the
  compile-time-checked format overload. Typed values belong in fields.
- [x] **Duplicate keys are the caller's responsibility.** Debug builds check that
  no field key equals an enabled header key, the message key or the source
  key, via an overridable `JSPDLOG_ASSERT` (defaults to `assert`). Bound
  context is checked once in `with()`, per-call fields on each call. Release
  builds do no checks.

### 0.3.0: value types

Field keys are always strings; field values should cover as much of JSON as
possible, so numbers, booleans and nested data stay filterable as such
(`"context":123`, not `"context":"123"`).

- [x] Already supported: strings, `bool`, all integers, floating point (NaN/Inf →
  `null`), `nullptr`, nested `fields`, `raw_json`.
- [x] `std::optional<T>` (empty → `null`).
- [x] Enums: name if the enum is {fmt}-formattable, otherwise the underlying
  number.
- [x] `std::chrono` durations (number plus unit in the key is the caller's
  choice; default milliseconds as a number) and `system_clock` time points
  (RFC 3339 UTC string with milliseconds).
- [x] Ranges (`std::vector`, `std::array`, `std::span`, ...) → JSON arrays;
  string-keyed maps → JSON objects; recursive, so `std::vector<fields>`
  works.
- [x] `std::variant` → whichever alternative is active.
- [x] Customization point for user types, e.g. ADL
  `void jspdlog_serialize(jspdlog::json_writer&, const T&)`, with no JSON
  library needed.
- [x] Lazy values: a callable evaluated only when the line is written; a braced
  list is serialized only then too.
- [x] Optional level macros with compile-time removal (`JSPDLOG_ACTIVE_LEVEL`).
- [x] Fuzz target for nested value types (section 6, target 5).

### 0.4.0: correctness and schema

- [x] **UTF-8.** Replace invalid sequences with U+FFFD (default), or pass them
  through or `\u`-escape them, as a compile-time setting (decision 19).
  Optionally escape U+2028/2029.
- [x] **Level names.** Mapping table (`warning` vs `warn`, uppercase) plus an
  optional numeric severity field.
- [x] **Timestamps.** RFC 3339 in ms (default), µs or ns precision, or epoch
  milliseconds.
- [x] **Schema presets** for common ingestion formats: Elastic ECS (`@timestamp`,
  `log.level`), OpenTelemetry log data model, GCP (`severity`), Datadog.
  Presets are just pre-filled options structs. The call site can be written as
  top-level fields (`source_flat`), which ECS and OpenTelemetry need.
- [x] **Exceptions.** `logger.error(ex, "...")` emits
  `"error":{"type":...,"message":...}`, with the nested causes under `cause`.
  An exception is also a value type.

### 0.5.0: ergonomics

- [x] Keys known at compile time: `"name"_key` is checked at compile time
  (C++20) and copied into the line without an escape scan. Kept because the
  benchmark shows at least 5 percent on a braced list of six fields over string
  keys; MSVC does not fold the scan of a string literal.
- [x] Error-handler helper (`make_error_handler`) that reports sink failures as
  JSON without deadlocking spdlog's non-recursive error mutex.
- [x] `SPDLOG_USE_STD_FORMAT` builds, for spdlog v1 with C++20. The value-form
  trait needs no fallback: a disabled `std::formatter` is not default
  constructible, so the same test works.

### 0.6.0: integration and packaging

- [x] Factory helpers that use no globals: stdout and stderr JSON lines,
  rotating file, async with an owned thread pool (v1) or `async_sink` (v2).
- [x] Trace context: a `traceparent` parser and helpers to bind `trace_id` /
  `span_id` / `trace_flags` (OpenTelemetry), or the names of each preset, as
  child-logger fields.
- [x] Optional integration headers, never required by the core:
  `jspdlog/nlohmann.h` (`nlohmann::json` as a value type); glaze: README
  recipe.
- [x] vcpkg port and Conan recipe in the repository, tested in CI; they are
  submitted upstream after the `v0.6.0` tag.
- [x] Track spdlog v2's first tagged release: there is none yet, so a weekly
  job builds against the head of the `v2.x` branch, and the default pin moves
  to the tag when it appears.

### 0.7.0: sink schema and call API (breaking)

- [x] `json_options` are applied by the `json_formatter` of each sink and by
  nothing else; where the fields need a key from them, the payload holds a key
  marker. `error_cause_key` names the nested cause.
- [x] Options that write a key twice throw when a formatter is created.
- [x] `with()` copies only the bound fields, and `json_logger::attach` wraps a
  logger without installing a formatter.
- [x] One message type, `basic_message`, for format strings and runtime
  strings: seven overloads per level instead of eleven.
- [x] Public `call_site` and `json_logger::at()`, so a wrapper function logs
  for its caller.
- [x] `std::exception_ptr` as the exception of a call.
- [x] A null `json_logger`: default-constructed or moved-from.
- [x] The payload is copied into spdlog's buffer in bulk, kept because the
  benchmark shows a gain on GCC and MSVC. Formatting the message straight into
  the payload was measured too and left out: no gain beyond the noise, and
  slower when the message needs escaping.

### 1.0.0: stable

- API freeze and semantic versioning.
- Long fuzzing runs on a schedule and, if accepted, OSS-Fuzz (section 6).
- Published benchmarks, including multi-threaded and async.
- Documentation site with a migration guide from 0.x.

### Ideas to measure (unscheduled)

Kept only if the benchmark shows a gain on GCC and MSVC, as in 0.5.0.

- Copy bound and per-call fields in one piece when no per-call key appears
  among the bound keys. A `fields` object per call on a logger without bound
  fields already takes this path (0.5.0 halved its cost on MSVC); with bound
  fields, each field is still written one by one after key scans. Measure
  `with()` + a `fields` object and `with()` + a braced list, and check that
  the cost of the overlap check does not eat the gain for short lists.

Not planned for 1.0.0:

- `raw_json_view`, a `raw_json` that refers to text instead of owning it.
- A factory for a basic file logger. The one for daily files is done.
- A timestamp style `epoch_nanos`.

## 6. Fuzzing

jspdlog's main promise is that every line is one valid JSON object, whatever
the input. Fuzzing tests exactly that promise, with inputs nobody would write by
hand: invalid UTF-8, control bytes, quotes and backslashes in keys and logger
names, spdlog pattern flags, extreme numbers, and payloads that imitate
jspdlog's own fields.

### Setup

How to build, run and extend the targets, and the rules for saved inputs, is in
[CONTRIBUTING.md](CONTRIBUTING.md#fuzzing). In short: libFuzzer with ASan and
UBSan from the `clang-fuzz` preset, every saved input replayed as a CTest case
with the label `fuzz-replay` on every compiler, and an oracle that parses each
line with nlohmann/json.

### Targets

| #   | Target                    | Input                                                                                                         | Checks                                                                                                                              |
| --- | ------------------------- | ------------------------------------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------- |
| 1   | `escape`                  | Raw bytes                                                                                                     | The escaped string decodes to the input with each invalid part replaced, for every input, as an independent decoder shows.          |
| 2   | `fields`                  | A byte-coded sequence of operations: insert typed values under fuzzed keys, merge, `with()`, per-call fields  | The line parses; keys, values, insertion order and override rules match a simple reference model.                                   |
| 3   | `logger_line`             | Fuzzed logger name, header keys, time type, eol and message                                                   | Every line is one object; header fields are present with the configured keys; the message round-trips, also as a `traceparent`.     |
| 4   | `foreign_payload` (0.2)   | Raw payloads logged directly on the underlying `spdlog::logger`, with prefixes of the token and damaged parts | A foreign payload appears only inside the message; one with the real token is split by its sizes, and nothing is read past its end. |
| 5   | `value_types` (0.3, done) | `FuzzedDataProvider`-built nested optionals, variants, ranges and maps                                        | The parsed value equals the serialized structure.                                                                                   |
| 6   | `numbers`                 | Bit patterns for every integer width, `float`, `double`, `long double`                                        | Integers round-trip exactly; floats round-trip; NaN and infinity become `null`.                                                     |

### CI

- **Pull requests:** a `fuzz` job builds the `clang-fuzz` preset and runs each
  target for 60 seconds. A crash fails the job and uploads the reproducer as an
  artifact.
- **Manual runs** take the run time per target as an input, for deeper runs.
- **Weekly** scheduled run of 30 minutes per target, opening an issue on a
  crash.
- **1.0:** apply to OSS-Fuzz for continuous fuzzing.

### Rules

- A fuzz finding is fixed with its minimized input added to
  `test/fuzz/regressions/`, so it replays in every build.
- Targets must be deterministic and fast (no sleeps, no files, no network), so
  that replay works on every platform.

## 7. Non-goals

- Our own sink or backend. spdlog's sinks are the reason to build on spdlog.
- Thread-local or global context (MDC). It contradicts principles 2 and 3; if
  ever added, only as a separate opt-in header.
- A logger registry or "get logger by name".
- Parsing JSON or validating `raw_json`.
- Pretty-printed or multi-line output.

## 8. spdlog v1 / v2 compatibility notes

| Area                  | v1.x (1.12 to 1.17)                                                  | v2.x (untagged branch)     | jspdlog handling                                               |
| --------------------- | -------------------------------------------------------------------- | -------------------------- | -------------------------------------------------------------- |
| Level type            | `spdlog::level::level_enum`                                          | `enum class spdlog::level` | `jspdlog::level` alias; `jspdlog::level::info` works for both  |
| Logger level getter   | `level()`                                                            | `log_level()`              | wrapped in `json_logger::log_level()`                          |
| `log_msg` level field | `level`                                                              | `log_level`                | internal helper (formatter)                                    |
| Level names           | `spdlog::level::to_string_view`                                      | `spdlog::to_string_view`   | internal helper (formatter)                                    |
| {fmt} include         | bundled or external via `<spdlog/fmt/fmt.h>`; `std::format` optional | external `<fmt/format.h>`  | version switch; `std::format` mode supported for v1 with C++20 |
| Async                 | `async_logger` + thread pool                                         | `async_sink`               | `make_async_logger`, or your own with `adopt()` for v1         |
| Async `discard_new`   | not in 1.12                                                          | yes                        | `make_async_logger` throws where it is missing                 |
| Rotating file path    | `std::string`, or `std::wstring` by setting                          | `std::filesystem::path`    | factories take `spdlog::filename_t`                            |
| Global logger         | `set_default_logger`                                                 | `set_global_logger`        | not used by jspdlog                                            |
| Registry              | `register_logger`, `get`, global `set_pattern` etc.                  | removed                    | not used; README lists the safe and breaking calls             |
| Async worker errors   | the logger's error handler                                           | `async_sink`'s own handler | documented in README; `make_async_logger` installs both        |
| Library form          | header-only or compiled                                              | compiled                   | transparent                                                    |

The differences are small enough for **one header** with a few `#if`s;
separate per-version headers aren't needed.

## 9. Decisions (2026-11-21 to 2026-11-29)

| #   | Question                                | Decision                                                                                                                                                                                                                                                                                                                                      |
| --- | --------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 1   | Key order                               | Insertion order: outer context, inner context, per-call fields, message. A replaced key keeps its position.                                                                                                                                                                                                                                   |
| 2   | Source location                         | Always captured; written only when enabled (off by default); file base name.                                                                                                                                                                                                                                                                  |
| 3   | Fields that clash with header keys      | Caller's responsibility. Debug-build `JSPDLOG_ASSERT`, like bounds checks in `std::vector`; no release cost.                                                                                                                                                                                                                                  |
| 4   | Value types                             | Keys are strings; values map to native JSON types wherever possible (section 5, milestone 0.3.0). The message is always a string; `info(value)` takes runtime strings only.                                                                                                                                                                   |
| 5   | Naming                                  | `jspdlog::fields`, `logger.with(...)`.                                                                                                                                                                                                                                                                                                        |
| 6   | Payload token                           | One immutable process-wide token. Accepted exception to "no global state": it is a constant, not configurable shared state. `adopt()` keeps installing the formatter.                                                                                                                                                                         |
| 7   | Minimum spdlog                          | 1.12.                                                                                                                                                                                                                                                                                                                                         |
| 8   | Raw-message sinks                       | A documented route per sink, no stripping helper; `mongo_sink` and `kafka_sink` unsupported.                                                                                                                                                                                                                                                  |
| 9   | Source `file`                           | Base name, written by the formatter from 0.2.0 on.                                                                                                                                                                                                                                                                                            |
| 10  | Process id                              | Cached, because getpid is a system call on Linux; a pthread_atfork handler clears it in a forked child.                                                                                                                                                                                                                                       |
| 11  | Per-call key replacing a context key    | Context position: a key stays where it first appeared.                                                                                                                                                                                                                                                                                        |
| 12  | Getter name for bound fields            | `context()`.                                                                                                                                                                                                                                                                                                                                  |
| 13  | Deprecated aliases for 0.1 names        | None, clean rename.                                                                                                                                                                                                                                                                                                                           |
| 14  | Test option name                        | `JSPDLOG_TEST_NLOHMANN_INTEROP` becomes `JSPDLOG_TEST_WITH_NLOHMANN`.                                                                                                                                                                                                                                                                         |
| 15  | Releases                                | Each milestone is tagged `v0.N.0` when complete; the API may break between minor versions until `v1.0.0`.                                                                                                                                                                                                                                     |
| 16  | Per-call fields (2026-11-24)            | A braced list passed to a logging call is a separate type, `detail::call_fields`, that holds references to its keys and values and is serialized only when the line is written; at most 16 pairs. A disabled call costs a few nanoseconds, with no change at the call site.                                                                   |
| 17  | Lazy values (2026-11-24)                | A value in a per-call braced list may be a callable taking no arguments, run only when the line is written. `fields` and `with()` reject callables at compile time, and a type with a JSON form is never lazy.                                                                                                                                |
| 18  | Level macros (2026-11-24)               | Optional `JSPDLOG_*` statement macros skip every argument of a call whose level is off. `JSPDLOG_ACTIVE_LEVEL` is read only inside macros, so translation units with different values link together. A removed call is `if (false)`, not `(void)0`, so it stays type-checked and its variables stay used.                                     |
| 19  | UTF-8 policy (2026-11-24)               | Replaced by decision 37.                                                                                                                                                                                                                                                                                                                      |
| 20  | Escaped invalid bytes (2026-11-24)      | Replaced by decision 37.                                                                                                                                                                                                                                                                                                                      |
| 21  | Optional headers (2026-11-26)           | The core stays one header, `jspdlog/jspdlog.h`. Factories and `jspdlog/nlohmann.h` are optional headers next to it, because they need more spdlog headers or another library.                                                                                                                                                                 |
| 22  | Glaze and OTel C++ (2026-11-26)         | README recipes, no headers: a few lines each, while a header would need its own CI leg and version tracking.                                                                                                                                                                                                                                  |
| 23  | Trace id formats (2026-11-26)           | Each vendor's current documentation decides: Google Cloud gets the bare trace id unless a project is given, and Datadog the full 128-bit id in hex under `trace_id`.                                                                                                                                                                          |
| 24  | Options of a sink (2026-11-28)          | Replaced by decision 39.                                                                                                                                                                                                                                                                                                                      |
| 25  | Position of an exception (2026-11-28)   | Replaced by decision 34.                                                                                                                                                                                                                                                                                                                      |
| 26  | Duplicate option keys (2026-11-28)      | Creating a formatter throws `std::invalid_argument`. Such options always wrote duplicate keys, which parsers reject or resolve silently, and constructors already throw for a null sink.                                                                                                                                                      |
| 27  | `json_logger::attach` (2026-11-28)      | Wraps a logger without installing a formatter, so sinks configured once keep their schema. A sink cannot be asked for its formatter, so per-logger options on a shared sink are not offered.                                                                                                                                                  |
| 28  | One message type (2026-11-28)           | One `basic_message` takes format strings with arguments, `fmt::runtime`, and without arguments any string, literals included, which is written as it is. It replaces `basic_format_here` without an alias, and each level has seven overloads instead of eleven. Every call resolves as before.                                               |
| 29  | Call sites (2026-11-28)                 | `call_site` is public, default-constructible through a tag, so that `call_site where = {}` works and no string converts to it, and passed on with `json_logger::at()`.                                                                                                                                                                        |
| 30  | Null logger (2026-11-28)                | A default-constructed or moved-from `json_logger` writes nothing, so a member can be set later and a moved-from object is safe.                                                                                                                                                                                                               |
| 31  | Settings that differ (2026-11-28)       | MSVC and clang-cl reject translation units with different text settings through `#pragma detect_mismatch`, at no run-time cost. No version namespace.                                                                                                                                                                                         |
| 32  | Const `flush` (2026-11-28)              | `flush()` is const because it changes no setting; `set_level` and `flush_on` do, and stay non-const.                                                                                                                                                                                                                                          |
| 33  | `at()` and macros (2026-11-29)          | What `at()` returns owns a copy of the logger, which costs two shared-pointer copies on `at()` calls only. So it may be kept, the macros take it as it is, and no lifetime attribute or borrowing path is needed.                                                                                                                             |
| 34  | One rule for reserved keys (2026-11-28) | The error key of an exception call is one more reserved key, and the exception always follows the bound fields. A field with a reserved key is the caller's mistake: release builds write the line unchecked, debug builds assert, and `reserved_keys` lets users check. No run-time policy: every line on every sink would pay for a search. |
| 35  | Factory options (2026-11-28)            | Every factory reports errors as JSON by default, set by `json_errors` in `factory_options` or `async_options`. The constructors, `adopt` and `attach` keep spdlog's handler, as the low-level way. The settings of a rotating file are a struct, `rotating_options`.                                                                          |
| 36  | Static fields (2026-11-28)              | `json_options::static_fields` belongs to the sink, so every line carries it, third-party lines and error reports included. Its text is serialized when the fields are built, its keys are reserved keys, and a clash with a key of the options throws. The presets leave it empty.                                                            |
| 37  | Invalid UTF-8 (2026-11-29)              | Always replaced by U+FFFD, with no setting. An escaped byte decodes as another character, so data changed without a sign, and copied bytes made lines that are not JSON. A build that defines the old policy macro fails with an `#error`.                                                                                                    |
| 38  | Testing header (2026-11-29)             | `jspdlog/testing.h`, an optional header, has the capture sink that users otherwise write by hand. It does not parse lines, so it needs no JSON library.                                                                                                                                                                                       |
| 39  | The exception of a call (2026-11-29)    | `json_options` describe a sink, and only its formatter applies them. The schemas name the members of the exception of the event only, so the payload holds that one in a section of its own, which the formatter writes under its keys. An exception that is a value has fixed keys, so no key markers travel through writers and `fields`.   |
| 40  | `json_logger::clone` (2026-11-29)       | A logger of its own name and level on the same sinks, with the context, token and bound fields shared. It is what a library does instead of a second wrapper, so no token is ever made twice for a sink. The clone keeps its source alive, for spdlog v1's asynchronous logger.                                                               |
| 41  | Token mismatches (2026-11-29)           | A payload that is right in everything but its token fires `JSPDLOG_ASSERT`, since ordinary text practically never looks like that. Release builds escape it into the message as any other foreign payload. No global state or synchronization between modules.                                                                                |
| 42  | A value that throws (2026-11-29)        | The line is kept, with a placeholder for the value, so an `error()` call that describes a failure cannot vanish because one field failed. No separate report: spdlog v1 cannot read a logger's error handler, and the placeholder says what happened. A message whose formatting throws still drops the line, as in spdlog.                   |
| 43  | Sensitive values (2026-11-29)           | `redacted()` and `masked()` wrap a value where it is logged, which costs nothing for lines that do not use them. No redaction by key in the sinks.                                                                                                                                                                                            |
| 44  | Paths and bytes (2026-11-29)            | A path is its UTF-8 string, detected as a range of itself with `u8string`, so the core does not include `<filesystem>`. Bytes stay an array of numbers unless `as_hex` or `as_base64` says otherwise, so no existing line changes.                                                                                                            |

## 10. Quality gates (every milestone)

- CI matrix: GCC, Clang, AppleClang and MSVC; C++17 and C++20; spdlog 1.12,
  latest 1.x and pinned v2.x.
- Sanitizers (ASan/UBSan, TSan for async), coverage, clang-tidy.
- Warnings as errors in tests and examples.
- From 0.2: fuzz targets run on every pull request and their saved inputs
  replay in every build.
- Every example's output is checked to parse as JSON.
- Benchmark run in CI, reported but not gating.
