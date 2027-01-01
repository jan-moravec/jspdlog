"""Check jspdlog's header comments and Markdown files against the rules in AGENTS.md.

Headers: every header under include/ starts with a /** */ file comment that has an @brief, placed above #pragma once.
Comments have no backticks and use /** */ or //, not the triple-slash form. A docs/ page that a comment names exists.

Markdown: relative links point to files that exist, and anchors to headings that exist. Each C++ block of the README is
part of a program in example/, so that it compiles.

A README or a docstring that gets too long is a warning, which does not fail the check.

Invoked from pre-commit.
"""

from __future__ import annotations

import re
import subprocess
import sys
import textwrap
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
COMMENT_RE = re.compile(r"/\*.*?\*/|//[^\n]*", re.S)
DOCS_PAGE_RE = re.compile(r"docs/[\w./-]+\.md")
FENCE_RE = re.compile(r"^( *)```(\w*)\n(.*?)^\1```$", re.M | re.S)
LINK_RE = re.compile(r"\]\(([^()\s]+)\)")
# Table rows, badges, comments and the targets of links.
NOT_PROSE_RE = re.compile(r"^\|[^\n]*$|^\[?!\[[^\n]*$|<!--.*?-->|\]\([^)]*\)", re.M | re.S)
MAX_README_WORDS = 1500
MAX_DOCSTRING_LINES = 30


def line_of(text: str, offset: int) -> int:
    return text.count("\n", 0, offset) + 1


def check_header(text: str) -> tuple[list[str], list[str]]:
    """Return the problems and the warnings of a header."""
    problems, warnings = [], []
    head = text.lstrip()
    pragma = head.find("#pragma once")
    if pragma < 0 or not head.startswith("/**") or "@brief" not in head[:pragma]:
        problems.append("1: header does not start with a /** */ file comment with @brief above #pragma once")
    for match in COMMENT_RE.finditer(text):
        comment = match.group()
        line = line_of(text, match.start())
        if comment.startswith("///"):
            problems.append(f"{line}: triple-slash comment, use /** */")
        if "`" in comment:
            problems.append(f"{line_of(text, match.start() + comment.index('`'))}: backtick in comment")
        problems += [
            f"{line}: {page} does not exist" for page in DOCS_PAGE_RE.findall(comment) if not (ROOT / page).is_file()
        ]
        length = len(re.sub(r"@code.*?@endcode", "", comment, flags=re.S).splitlines())
        if comment.startswith("/**") and length > MAX_DOCSTRING_LINES:
            warnings.append(f"{line}: docstring of {length} lines without its example, more than {MAX_DOCSTRING_LINES}")
    return problems, warnings


def without_code(text: str) -> str:
    """Blank out the code blocks and keep the line numbers."""
    return FENCE_RE.sub(lambda match: "\n" * match.group().count("\n"), text)


def anchors(text: str) -> set[str]:
    """Return the anchors that GitHub makes from the headings."""
    found: set[str] = set()
    for heading in re.findall(r"^#{1,6} +(.+?) *$", without_code(text), re.M):
        plain = re.sub(r"\[([^]]*)\]\([^)]*\)", r"\1", heading).lower()
        slug = re.sub(r"[^\w\- ]", "", plain).replace(" ", "-")
        name, count = slug, 0
        while name in found:
            count += 1
            name = f"{slug}-{count}"
        found.add(name)
    return found


def check_links(path: Path, text: str) -> list[str]:
    problems = []
    prose = without_code(text)
    for match in LINK_RE.finditer(prose):
        target, _, anchor = match.group(1).partition("#")
        if re.match(r"[a-z]+:", target):
            continue
        file = (path.parent / target).resolve() if target else path
        if not file.exists():
            problems.append(f"{line_of(prose, match.start())}: {target} does not exist")
        elif anchor and file.suffix == ".md" and anchor not in anchors(file.read_text(encoding="utf-8")):
            problems.append(f"{line_of(prose, match.start())}: {match.group(1)} has no such heading")
    return problems


def unindented(code: str) -> str:
    return textwrap.dedent(code).strip("\n") + "\n"


def check_readme(text: str) -> tuple[list[str], list[str]]:
    """Return the C++ blocks that no example has, at any indentation, and a warning if the prose is too long."""
    examples = [path.read_text(encoding="utf-8") for path in sorted((ROOT / "example").glob("*.cpp"))]
    problems = []
    for match in FENCE_RE.finditer(text):
        if match.group(2) != "cpp":
            continue
        block = unindented(match.group(3))
        if not any(textwrap.indent(block, " " * indent) in example for example in examples for indent in (0, 4, 8)):
            problems.append(f"{line_of(text, match.start())}: this C++ block is in no program of example/")
    words = len(NOT_PROSE_RE.sub(" ", without_code(text)).split())
    warnings = [f"1: {words} words of prose, more than {MAX_README_WORDS}"] if words > MAX_README_WORDS else []
    return problems, warnings


def tracked(pattern: str) -> list[Path]:
    """Return the files that git knows or would add, so that build directories stay out."""
    command = ["git", "ls-files", "--cached", "--others", "--exclude-standard", "--deduplicate", "--", pattern]
    names = subprocess.run(command, cwd=ROOT, check=True, capture_output=True, text=True).stdout.splitlines()
    return [ROOT / name for name in sorted(names) if (ROOT / name).is_file()]


def main() -> int:
    problem_count = 0
    files = tracked("include/*.h") + tracked("*.md")
    for path in files:
        text = path.read_text(encoding="utf-8")
        if path.suffix == ".h":
            problems, warnings = check_header(text)
        else:
            problems, warnings = check_links(path, text), []
            if path == ROOT / "README.md":
                more, warnings = check_readme(text)
                problems += more
        name = path.relative_to(ROOT).as_posix()
        for problem in problems:
            print(f"{name}:{problem}")
        for warning in warnings:
            print(f"{name}:{warning} (warning)")
        problem_count += len(problems)
    print(f"check-docs: {problem_count} problem(s) in {len(files)} file(s)")
    return 1 if problem_count else 0


if __name__ == "__main__":
    sys.exit(main())
