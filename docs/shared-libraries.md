# Shared libraries

Read this page if your program has DLLs or shared libraries that log through the same sinks. If it is one executable
with static libraries, you can skip it.

One rule makes logging work on every platform:

> The module that owns a sink creates the loggers and the error handlers for it. The other modules receive a
> `json_logger`, or `clone()` one.

So a library takes a logger and makes its own from it:

```cpp
void storage::init(const jspdlog::json_logger &app)
{
    log_ = app.clone("storage");          // its own name, same sinks
    log_.set_level(jspdlog::level::warn);  // the app's logger keeps its level
}
```

The clone starts with the level, the flush level and the error handler of the original, and keeps the bound fields. It
also keeps the original logger alive, with the worker thread of an async logger.

What a module must not do with a sink that it does not own is construct a `json_logger`, call `wrap()` or
`install_json_formatter()`, or create an [`error_handler`](errors-and-limits.md#the-json-error-handler).

## Why

A sink recognizes the lines of jspdlog by a [random token](../DESIGN.md#the-token), which is stored in the code of
jspdlog. Since jspdlog is a header, each module can have a copy of that code, and then it has its own token. The token
travels inside a `json_logger`, which is why a logger that you pass on or clone works everywhere.

| Platform and build                                                           | One token for all modules             |
| ---------------------------------------------------------------------------- | ------------------------------------- |
| One executable with static libraries                                         | yes                                   |
| Linux and macOS shared libraries, default visibility                         | usually: the loader merges the copies |
| Linux and macOS with `-fvisibility=hidden`, `-Bsymbolic` or a version script | no                                    |
| Windows DLLs                                                                 | no                                    |

## When the rule is broken

The lines are still valid JSON, but the fields end up inside the message. Whose lines these are depends on what the
module did:

| What a module does with a sink it does not own                 | What happens                                              |
| -------------------------------------------------------------- | --------------------------------------------------------- |
| `wrap(logger, keep_formatters)` and log                        | its lines have the fields inside the message              |
| construct, `wrap(logger, options)` or `install_json_formatter` | the owner's lines have the fields inside the message      |
| `error_handler` with that sink as `error_report_options::sink` | the sink's formatter escapes each report into the message |

Debug builds report such lines through [`JSPDLOG_ASSERT`](errors-and-limits.md#your-own-assert). They also report lines
from another version of jspdlog, because all modules of a process should use the same one.

Example: [16_libraries.cpp](../example/16_libraries.cpp).
