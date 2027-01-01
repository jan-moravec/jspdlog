# AGENTS.md: build, test and comment policy for AI agents

This file is the binding, agent-facing summary. Read it before changing code or running a build. Humans should use
[CONTRIBUTING.md](CONTRIBUTING.md) for the full development guide.

## Who owns what

Facts may appear in two places. An explanation has one home, and everything else links to it.

| Content                                                   | Home              |
| --------------------------------------------------------- | ----------------- |
| What jspdlog is, whether it fits, how to start            | `README.md`       |
| How to do a task, and how features work together          | `docs/`           |
| What a function does, its errors, lifetimes, thread rules | its docstring     |
| Why jspdlog is built this way                             | `DESIGN.md`       |
| Why a line of code looks odd                              | a `//` comment    |
| How to build, test and release                            | `CONTRIBUTING.md` |

Docstrings state the contract. Guides explain usage. `DESIGN.md` explains why. When a behavior changes, one or two places
should need an edit. If you find a third, turn it into a link.

Packages install the headers without `docs/`, so a docstring states the rule itself, and a pointer such as
`See docs/shared-libraries.md.` only leads to more.

## Writing

These rules hold for the README, the guides in `docs/` and, where they fit, for comments.

- Start with the common case and code. Exceptions to the rule come last.
- Write paragraphs when the thoughts connect. Use a list for things you could count, and do not start each item with a
  bold phrase.
- Join short sentences that belong together. A row of short sentences of the same shape reads like a list of facts.
- No slogans, and no closing line that sums up the paragraph. Say what happens, in plain words.
- Do not give every section the same parts or the same length. Common things get room, rare things get a line.
- Leave things out. What one reader in a thousand needs does not belong in the README.

The README stays under about 1,500 words of prose, not counting code and tables. New details go to `docs/`.

## Comments and Doxygen

Before you add a comment, imagine it gone. If nobody would get anything wrong, leave it out.

The comments in `include/` follow these rules as well. Match the example below.

1. The header starts with a file comment, above `#pragma once`. It has `@file`, a one-sentence `@brief`, then what the
   header is for and what it needs. How it works belongs in `DESIGN.md`.
1. Every public type and function has a `/** */` comment with a `@brief` of one sentence. Members, `detail` and private
   members get a comment only when the name and the type leave a question open, such as a unit, an owner or a reason.
1. No backticks in comments. Write json_logger, not the name in backticks. Put longer code in `@code` / `@endcode`
   blocks, at most one short block per comment.
1. Say why and how to use it. Do not restate the name: "Returns the size" on size() adds nothing.
1. Describe current behavior only. No history, no "previously", "no longer", "legacy", issue or PR numbers.
1. Keep it short, about 20 lines for a class and 10 for a function. Use `@throws` for what a public function throws.
   Use `@param` and `@return` only when they add information the name and type do not.
1. Let clang-format wrap the text at 120 columns. Write each paragraph as one long line, then run clang-format.
1. Every comment must be true. Check what the code does before writing about it.

`scripts/check-docs.py` checks rules 1 (file comment), 3 (backticks) and that no `///` comments are used. It also checks
the links between the Markdown files, and that each C++ block of the README is part of a program in `example/`. It warns
about a README or a docstring that gets too long. pre-commit runs it.

```cpp
/**
 * @brief Typed key/value fields for a log line, serialized when they are set.
 *
 * Pass them per call, usually as a braced list, or bind them to a child logger with json_logger::with.
 * Values keep their JSON type, so numbers and booleans stay filterable as such.
 */
class fields
```

## Naming and style

- Naming follows spdlog: `snake_case` types, functions and members; `CamelCase` template parameters; private members end
  with an underscore. `.clang-tidy` enforces it.
- Formatting is the repository's `.clang-format`, applied by pre-commit. Do not reformat unrelated code.
- The core header `include/jspdlog/jspdlog.h` must stay self-contained with no dependency beyond spdlog and {fmt}.
  Anything that needs more spdlog headers or another library goes into an optional header next to it, such as
  `jspdlog/factories.h`, `jspdlog/macros.h`, `jspdlog/presets.h`, `jspdlog/error_handler.h` or the JSON library
  headers such as `jspdlog/nlohmann.h`.
- Support spdlog v1.x (1.12 or newer) and v2.x. Put version differences behind `JSPDLOG_SPDLOG_V2`.

## Non-negotiable rules

- Run commands from the repository root.
- Use the CMake presets. Do not improvise with `cmake --build <dir>`, `ctest --test-dir ...` or direct test executables.
- On Windows, run `.\scripts\Enter-DevShell.ps1` in the same PowerShell session that runs CMake. Without it Ninja cannot
  find the MSVC compiler or the standard headers.
- Warnings are errors in preset builds. Fix them in the header; do not silence them in `cmake/CompilerWarnings.cmake`.
- Do not commit, push or tag unless the user asked for it.

## Default validation

Windows (MSVC):

```powershell
.\scripts\Enter-DevShell.ps1
cmake --workflow --preset release
```

Linux and macOS:

```sh
cmake --workflow --preset release
```

The workflow configures, builds and runs the tests. Iterate with the stages you need:

```sh
cmake --preset release          # after CMake or preset changes
cmake --build --preset release
ctest --preset release
ctest --preset release -R json_options    # one Catch2 test case by name
```

## Validation by change type

- Documentation only: no build. Check that documented commands and preset names exist. A change to a C++ block needs the
  `release` workflow, because the README's blocks come from `example/`. Compile a changed block of a guide once.
- Any header or CMake change: the `release` workflow.
- Code that differs between spdlog versions: the default build uses spdlog v1.17.0. Also configure a build with the
  spdlog v2 commit that CONTRIBUTING.md names, and one with `-DJSPDLOG_SPDLOG_GIT_TAG=v1.12.0` (the oldest supported
  release), for example `cmake --preset debug "-DJSPDLOG_SPDLOG_GIT_TAG=v1.12.0"`, then build and test with the `debug`
  presets. Keep the quotes: PowerShell splits an unquoted -D argument at the dots. On Windows, check spdlog 1.12 with
  the `release` presets, because {fmt} 9.1 inside spdlog 1.12 triggers STL4043 in MSVC debug builds. The debug check
  with 1.12 runs on Linux. A `-D` value stays in the build directory's cache. After the check, configure again with
  `"-DJSPDLOG_SPDLOG_GIT_TAG=v1.17.0"`, or later builds keep the old spdlog.
- Memory or undefined-behavior-sensitive changes: `clang-asan-ubsan` (Linux).
- Threading or async changes: `clang-tsan` (Linux).
- Escaping, formatter or `fields` changes: also `cmake --workflow --preset clang-fuzz` (Linux), then run each target in
  `test/fuzz` for 60 seconds as CONTRIBUTING.md describes. Add a minimized crash to `test/fuzz/regressions/<target>/`
  and never edit files under `test/fuzz/corpus` or `test/fuzz/regressions` by hand: they are byte-exact.
- Every change: `pre-commit run --all-files`.

## Common traps

- The Clang presets pin `clang-23` and Linux flags. Do not run them natively on Windows.
- `FetchContent` downloads spdlog, Catch2 and nlohmann/json on the first configure, which needs network access.
- MSVC mis-stringifies raw string literals that contain backslashes inside Catch2 assertion macros. Put such expected
  values in a local variable first.
- A test failing once may be a real failure. Rerun it once with the same preset and `-V` before drawing conclusions; do
  not disable tests to make a run green.
