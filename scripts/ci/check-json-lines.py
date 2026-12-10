"""Check that every non-empty line of a file is a JSON object. Used by CI on the examples' output."""

from __future__ import annotations

import json
import sys
from pathlib import Path


def reject_duplicate_keys(pairs: list[tuple[str, object]]) -> dict[str, object]:
    """Called for every object at any depth. Python's parser would keep the last of a repeated key."""
    result: dict[str, object] = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"duplicate key {key!r}")
        result[key] = value
    return result


def reject_constant(name: str) -> object:
    """NaN, Infinity and -Infinity are accepted by Python but are not JSON."""
    raise ValueError(f"{name} is not JSON")


def main() -> int:
    path = Path(sys.argv[1])
    lines = [line for line in path.read_text(encoding="utf-8").splitlines() if line.strip()]
    for number, line in enumerate(lines, start=1):
        try:
            value = json.loads(line, object_pairs_hook=reject_duplicate_keys, parse_constant=reject_constant)
        except ValueError as error:  # JSONDecodeError is a ValueError
            print(f"{path}:{number}: not valid JSON ({error}): {line}")
            return 1
        if not isinstance(value, dict):
            print(f"{path}:{number}: not a JSON object: {line}")
            return 1
    print(f"{path}: {len(lines)} valid JSON line(s)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
