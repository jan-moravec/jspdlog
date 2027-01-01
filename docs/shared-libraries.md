# Libraries and shared modules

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
[16_libraries.cpp](../example/16_libraries.cpp).
