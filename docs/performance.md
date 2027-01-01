# Performance

With the default settings of both libraries, a line of jspdlog takes about 75 to 115 nanoseconds more than a line of
plain spdlog text. If you log 10,000 lines per second, that is about 0.1 percent of one CPU core.

The table shows one log call on one thread. The sink formats the line and throws it away. The message is
`lost the connection to db1.example.com, trying again in 5 seconds (attempt 2 of 10)`.

| One log call                              | Linux, Clang 21 | Linux, GCC 13 | Windows, MSVC |
| ----------------------------------------- | --------------: | ------------: | ------------: |
| **Time, logger, level and message**       |                 |               |               |
| spdlog text (default pattern)             |          115 ns |        105 ns |        165 ns |
| jspdlog                                   |          165 ns |        165 ns |        250 ns |
| **The same, with process and thread ids** |                 |               |               |
| spdlog text                               |          255 ns |        235 ns |        230 ns |
| jspdlog (default options)                 |          190 ns |        190 ns |        280 ns |

The last two rows look odd, since jspdlog writes more and is faster on Linux. spdlog asks the system for the process ID
on every line there, and jspdlog remembers it.

Most of the overhead is a fixed cost for each line, so a short message shows it more. With the default options, `request 42 handled in 7 ms` takes about twice as long as with the default pattern of spdlog. Writing to a file takes about 1.7
times as long, because a JSON line has more bytes.

A field of the call costs about 20 to 30 ns. Bound fields are cheaper, because `with()` serializes them once, and each
line only copies the result. A call at a level that is off costs a few nanoseconds, if you [keep its arguments
cheap](guide.md#skipping-work-when-a-level-is-off).

A spdlog pattern that looks like JSON is no shortcut. It is slower than jspdlog on Linux and about as fast on Windows,
and it does not escape the message.

The numbers are for version 0.10.0 and the main branch. They come from one machine, with Linux in WSL 2, as the best of
15 runs, and they are rounded. [CONTRIBUTING.md](../CONTRIBUTING.md#benchmarks) describes how to run `jspdlog_overhead`
on your own machine.
