# Performance

Logging 10,000 lines per second with jspdlog takes about 0.1 percent of one CPU core more than plain spdlog text. That
is about 75 to 115 nanoseconds per line, with the default settings of both.

The table shows the time for one log call on one thread, with a sink that formats each line and throws it away. The
message is `lost the connection to db1.example.com, trying again in 5 seconds (attempt 2 of 10)`.

| One log call                              | Linux, Clang 21 | Linux, GCC 13 | Windows, MSVC |
| ----------------------------------------- | --------------: | ------------: | ------------: |
| **Time, logger, level and message**       |                 |               |               |
| spdlog text (default pattern)             |          115 ns |        105 ns |        165 ns |
| jspdlog                                   |          165 ns |        165 ns |        250 ns |
| **The same, with process and thread ids** |                 |               |               |
| spdlog text                               |          255 ns |        235 ns |        230 ns |
| jspdlog (default options)                 |          190 ns |        190 ns |        280 ns |

- **The process id is slow in spdlog on Linux.** spdlog asks the system for it on every line, and jspdlog remembers it.
  That is a large part of the difference in the last two rows.
- **Short messages show the overhead more**, because most of it is a fixed cost per line. With the default options,
  `request 42 handled in 7 ms` takes about twice as long as with spdlog's default pattern.
- **Writing to a file takes about 1.7 times as long** as with spdlog's default pattern, because a JSON line has more
  bytes.
- **A field costs about 20 to 30 ns.** Bound fields are serialized once, when you call `with`, and then only copied.
- **A level that is off costs a few nanoseconds.** See
  [Skipping work when a level is off](guide.md#skipping-work-when-a-level-is-off).
- **A spdlog pattern that only looks like JSON is not a safe shortcut.** It is slower than jspdlog on Linux and about as
  fast on Windows, and a quote in a message breaks the line. See [Why not plain spdlog](../README.md#why-not-plain-spdlog).

The numbers come from one machine, with Linux running in WSL 2, as the best of 15 runs, and are rounded. They are for
the main branch and version 0.10.0. Version 0.9.0 is slower. To measure on your own machine, run `jspdlog_overhead` as
described in [CONTRIBUTING.md](../CONTRIBUTING.md#benchmarks).
