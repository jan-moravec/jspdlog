# Security policy

## Supported versions

Security updates are applied only to the **latest minor release** on the default branch (`main`) and, when practical, to the most recent **Git tag** published on [Releases](https://github.com/jan-moravec/jspdlog/releases). Older tags may not receive backports.

## Reporting a vulnerability

Please **do not** open a public GitHub issue for undisclosed security vulnerabilities.

Instead, report details privately via one of these channels:

1. **GitHub private vulnerability reporting** (preferred if enabled on the repository): use **Security → Report a vulnerability**.
1. **Email**: contact the maintainer through the address shown on their [GitHub profile](https://github.com/jan-moravec) if private reporting is unavailable.

Include:

- A short description of the issue and its impact
- Steps to reproduce (build flags, sample input, or proof-of-concept)
- Affected versions or commit SHAs, if known

## What jspdlog protects against

Safe with untrusted input:

- messages and format arguments
- string values and the keys of map values
- odd keys in a braced list, which are escaped
- invalid UTF-8, which becomes U+FFFD
- values nested deeper than 256 levels, when jspdlog writes them
- text logged through any spdlog logger whose sink has a json_formatter, which stays valid JSON also when it looks like
  a payload

The caller's job:

- raw_json, which jspdlog does not check
- custom serializers, and values written by jspdlog/glaze.h, which the depth limit does not cover
- keys of fields, with() and static_fields, which throw std::invalid_argument for odd keys, so they should not come from
  data
- masked and redacted, which hide only the value they wrap
- the last keep_last characters of a masked text, which always show
- line length, which is unlimited unless max_line_size is set
- the number of lines, which is the application's job to limit
- a JSPDLOG_ASSERT handler that runs in production. It should not abort on the two reports that start with "jspdlog: a
  payload", because crafted text logged through plain spdlog can trigger them.
- an on_duplicate_key function that runs in production. It should not stop the program, as terminate_on_duplicate_key
  does, when keys of a braced list come from data, because a repeated key would trigger it.

A vulnerability is an invalid JSON line, or a crash or undefined behavior, from data passed through the safe paths
above.

## What to expect

- You should receive an initial acknowledgment within **7 days** when contact is possible.
- We will work with you on a fix and coordinated disclosure timeline before any public discussion.

Thank you for helping keep jspdlog and its users safe.
