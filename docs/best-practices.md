# Good logging

This page shows how to choose fields for your logs and use them to look up payments, requests and failures. If
you're new to jspdlog, start with the [guide](guide.md).

Here's the same failed payment logged as text and as fields. The service records amounts in euros:

```text
2026-05-13 09:00:00 [warning] payment of 120.5 failed for user 42
```

```json
{"timestamp":"2026-05-13T09:00:00.000+02:00","level":"warning","user_id":42,"amount":120.5,"message":"payment failed"}
```

To find users whose payments of more than 100 euros failed, you'd have to extract the amount from the text message.
In the JSON log, you can filter the numeric field:

```sh
jq 'select(.message == "payment failed" and .amount > 100) | .user_id' app.log
```

## Keep the message constant

Say what happened in the message, and put everything that varies into fields.

```cpp
logger.warn("payment of {} failed for user {}", amount, user_id);      // a new message for every payment
logger.warn({"user_id", user_id, "amount", amount}, "payment failed"); // one message, and two fields
```

With a constant message you can count how often payments fail, compare today with last week, and set an alert. Tools
can also [group equal messages](https://www.dash0.com/guides/logging-best-practices), which makes a long log short.
Format arguments still have their place, for example in a debug line that only a person will ever read.

## Agree on names and types

If one service writes `user_id` and another one `userId`, every query needs both, and the person who knows only one of
them gets half of the answer. Keep a short list of the names that all your services share. OpenTelemetry has
[rules for naming](https://opentelemetry.io/docs/specs/semconv/general/naming/) and ready names for common things, which
saves you the discussion.

The type matters as much as the name. A log store such as Elasticsearch picks the type of a field from the first value
it sees, and can reject later lines that do not fit. jspdlog writes the C++ type, so pass a number as a number and not
as a formatted string.

Put the unit into the key, as in `duration_ms`, because a bare `duration` leaves the reader guessing.
jspdlog writes every `std::chrono::duration` in milliseconds, whatever its C++ type. So 1500 microseconds become `1.5`,
and a key such as `duration_us` would be wrong. If you want another unit, convert the value to a number yourself.

Do not build a key from data. In Elasticsearch each new key becomes a new field of the index, and an index with too many
of them [is slow to search and needs a lot of
memory](https://www.elastic.co/docs/troubleshoot/elasticsearch/mapping-explosion). A map whose keys are user IDs has the
same effect, since its keys end up in the line as well. Log the ID as a value:

```cpp
logger.info({"scores", scores}, "round finished");                   // a std::map: a new key for each user
logger.info({"user_id", user_id, "score", score}, "round finished"); // two keys, however many users
```

## Bind the context once

Bind the request ID at the entry point and pass the child logger to the functions that do the work:

```cpp
const auto log = logger.with({"request_id", req.id});
```

You can then filter logs from that child by `request_id`. If the request crosses services, use
[`parse_traceparent`](integrations.md#trace-context) to read the incoming `traceparent` header and `trace_fields` to
add its trace and span IDs to the logger.

What is true for the whole process, such as the service and its version, goes into the options instead. Then every line
has it, also those of libraries that log through plain spdlog, and you can tell whether an error came with the last
release:

```cpp
jspdlog::json_options options;
options.static_fields = {"service", "checkout", "version", "2.4.1"};
```

## Write one summary line for each request

At the end of a request, job or message, log the outcome and the fields you expect to query together. Stripe calls it a
[canonical log line](https://stripe.com/blog/canonical-log-lines).

Without it, the facts about a request are spread over many lines. One has the path, another one the user, a third one
the status, and to ask "which paths are slow for which users" you first have to join them. With a summary line you
filter and group by any of its fields, much as in a database table with one row for each request.

Collect fields while the work runs, then log them in the handler that owns the outcome:

```cpp
void handle(const jspdlog::json_logger &logger, const request &req)
{
    using namespace std::chrono;
    const auto start = steady_clock::now();
    const auto elapsed = [&] { return duration_cast<milliseconds>(steady_clock::now() - start); };

    const auto log = logger.with({"request_id", req.id});
    jspdlog::fields summary{"method", req.method, "path", req.path, "user_id", req.user_id};
    try
    {
        summary.set("items", load_cart(req.user_id));
        summary.set("status", 200);
        summary.set("duration_ms", elapsed());
        log.info(summary, "request finished");
    }
    catch (...) // whatever was thrown, the request gets its line
    {
        summary.set("status", 500);
        summary.set("duration_ms", elapsed());
        log.error(std::current_exception(), summary, "request failed");
    }
}
```

Selected fields from the successful request:

```json
{"level":"info","request_id":"r-1","method":"GET","path":"/cart","user_id":42,"items":3,"status":200,"duration_ms":7,"message":"request finished"}
```

The failure path logs the fields collected so far. It handles the exception at the request boundary; if your caller
owns the failure response, let the exception reach that caller instead. The child logger already adds `request_id`, so
don't put it in the summary too: the line [would have it twice](guide.md#duplicate-keys).

The summary does not replace the other lines. They tell you what happened inside a request once the summary has told you
which request to look at. But many of them can then move to the debug level.

## Choose the level by what the reader should do

An error means that something failed and a person should look at it. A warning means that something went wrong and the
program coped, such as a retry that worked. Info is for the events that you want to see on a normal day, and debug for
what helps only while you search for a problem. If errors that nobody needs to act on are logged as errors, people stop
reading them, and an alert on the level becomes useless.

Let the environment decide the level, so that you can turn on debug lines without a new build:

```cpp
logger.set_level(jspdlog::level_from_env("APP_LOG_LEVEL").value_or(jspdlog::level::info));
```

## Log an exception once

A function that catches an exception, logs it and throws it again means well. But its caller does the same, and one
failure turns into three error lines that look like three failures. Dave Cheney puts the rule for Go as ["only handle
errors once"](https://dave.cheney.net/2016/04/27/dont-just-check-errors-handle-them-gracefully), and it fits C++ as
well: either handle the exception, which includes logging it, or pass it on.

To pass it on without losing what you know, nest it:

```cpp
catch (...)
{
    std::throw_with_nested(std::runtime_error("cannot load the cart"));
}
```

The handler logs the exception, and jspdlog includes the nested cause. Here are the relevant fields from a failure
on Linux:

```json
{"status":500,"error":{"type":"std::runtime_error","message":"cannot load the cart","cause":{"type":"std::system_error","message":"db1: Connection refused","code":111,"category":"generic"}},"message":"request failed"}
```

## Keep secrets out

Logs get copied to other systems, kept for months and read by people who have no access to the database. OWASP has [a
list of what should not be in them](https://cheatsheetseries.owasp.org/cheatsheets/Logging_Cheat_Sheet.html), which
includes passwords, access tokens, session IDs and card numbers. Don't put them in fields or messages. If you only
need to record that a value was present, `redacted(token)` writes `"[redacted]"` without reading it.
`masked(value, 4)` can reveal the last four characters, so use it only when those characters are safe to log.

Pass user input as a normal string field. jspdlog escapes quotes and line breaks in strings. Only use `raw_json`
for values you already know are valid JSON; jspdlog does not validate them.

## Test the lines that matter

Once an alert or a dashboard depends on a field, renaming it breaks something that no compiler sees. A test with
[`make_capture_logger`](guide.md#testing-your-logging) finds that in CI. Do this for the few lines that something
depends on, and leave the others free to change.

## Look at the result

Read your own logs while you develop, because you will notice the missing field before you need it. On the command line,
`jq` is enough:

```sh
jq -c 'select(.status >= 500) | [.request_id, .path, .error.message]' app.log
```

To scroll, search and filter in a window, try
[structured_log_viewer](https://github.com/jan-moravec/structured_log_viewer). It is by the author of jspdlog, opens
JSON Lines files and follows them while they grow.
