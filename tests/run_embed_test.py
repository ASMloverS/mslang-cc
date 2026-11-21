"""Run embed-example and require success with exact output streams."""

import argparse
import difflib
import subprocess
import sys
from pathlib import Path


def main(argv: list[str] | None = None) -> int:
    """Run one embed example variant and return its validation result."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--expected", type=Path, required=True)
    parser.add_argument("--script", type=Path)
    args = parser.parse_args(argv)

    command = [str(args.executable)]
    if args.script is not None:
        command.append(str(args.script))
    result = subprocess.run(
        command,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        check=False,
    )

    failures: list[str] = []
    if result.returncode != 0:
        failures.append(f"return code: expected 0, got {result.returncode}")
    expected_output = args.expected.read_text(encoding="utf-8")
    comparisons = (
        ("stdout", expected_output, result.stdout),
        ("stderr", "", result.stderr),
    )
    for label, expected, actual in comparisons:
        if actual == expected:
            continue
        diff = "".join(
            difflib.unified_diff(
                expected.splitlines(keepends=True),
                actual.splitlines(keepends=True),
                fromfile=f"expected {label}",
                tofile=f"actual {label}",
            )
        )
        failures.append(f"{label} difference:\n{diff}")

    if failures:
        print("\n".join(failures), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
