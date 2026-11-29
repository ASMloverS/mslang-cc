"""Unified test driver: discovers tests/ms/**/*.ms and runs them via mslang."""

import argparse
import difflib
import os
import shlex
import subprocess
import sys
import tempfile
from contextlib import nullcontext
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent
TESTS_MS_DIR = REPO_ROOT / "tests" / "ms"


def find_mslang_binary(explicit: Path | None) -> Path | None:
    """Resolves the CLI from an argument, MSLANG_BIN, or build output."""
    selected = explicit
    if selected is None and os.environ.get("MSLANG_BIN"):
        selected = Path(os.environ["MSLANG_BIN"])
    if selected is not None:
        return selected if selected.is_file() else None
    candidates: list[Path] = []
    for subdir in ("", "Debug", "Release", "RelWithDebInfo", "MinSizeRel"):
        for name in ("mslang", "mslang.exe"):
            candidates.append(REPO_ROOT / "build" / subdir / name)
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    return None


def discover_tests(pattern: str) -> list[Path]:
    """Returns sorted tests/ms/**/*.ms paths matching the glob filter."""
    if not TESTS_MS_DIR.is_dir():
        return []
    return sorted(
        path for path in TESTS_MS_DIR.rglob("*.ms") if path.match(pattern)
    )


def expected_exit_code(script: Path) -> int:
    """Reads an optional .exit companion, defaulting to success."""
    companion = script.with_suffix(".exit")
    if not companion.is_file():
        return 0
    return int(companion.read_text(encoding="utf-8").strip())


def companion_lines(script: Path, suffix: str) -> list[str]:
    """Returns the lines in an optional companion file."""
    companion = script.with_suffix(suffix)
    if not companion.is_file():
        return []
    return companion.read_text(encoding="utf-8").splitlines()


def test_command(mslang: Path, script: Path) -> list[str]:
    """Builds the command for a script, eval, or REPL fixture."""
    cliargs = script.with_suffix(".cliargs")
    if cliargs.is_file():
        command = [str(mslang)]
        for line_number, line in enumerate(
            companion_lines(script, ".cliargs"),
            start=1,
        ):
            try:
                command.extend(shlex.split(line))
            except ValueError as error:
                raise ValueError(
                    f"{cliargs}:{line_number}: {error}"
                ) from error
        return command
    if script.with_suffix(".stdin").is_file():
        return [str(mslang)]
    return [str(mslang), str(script)]


def resolve_ms_path(value: str) -> str:
    """Expands repository-relative MS_PATH entries to absolute paths."""
    resolved: list[str] = []
    for entry in value.split(os.pathsep):
        path = Path(entry)
        if entry and not path.is_absolute():
            path = REPO_ROOT / path
        resolved.append(str(path) if entry else "")
    return os.pathsep.join(resolved)


def fixture_environment(
    companion: Path,
    lines: list[str],
    temporary_dir: Path | None,
) -> dict[str, str]:
    """Parses fixture environment overrides with companion diagnostics."""
    overrides: dict[str, str] = {}
    for line_number, line in enumerate(lines, start=1):
        if not line:
            continue
        key, separator, value = line.partition("=")
        if not separator or not key:
            raise ValueError(
                f"{companion}:{line_number}: expected KEY=VALUE"
            )
        if temporary_dir is not None:
            value = value.replace("{tmp}", str(temporary_dir))
        if key == "MS_PATH":
            value = resolve_ms_path(value)
        overrides[key] = value
    return overrides


def test_environment(overrides: dict[str, str]) -> dict[str, str]:
    """Merges fixture overrides into a safely isolated environment."""
    environment = os.environ.copy()
    environment["MSLANG_HISTORY"] = ""
    environment.update(overrides)
    return environment


def validate_history(path: Path) -> list[str]:
    """Checks history existence, size, and consecutive duplicate entries."""
    if not path.is_file():
        return [f"history file not created: {path}"]
    lines = path.read_text(encoding="utf-8").splitlines()
    failures: list[str] = []
    if not lines:
        failures.append(f"history file is empty: {path}")
    if len(lines) > 1000:
        failures.append(
            f"history has {len(lines)} lines, expected at most 1000"
        )
    for previous, current in zip(lines, lines[1:]):
        if previous == current:
            failures.append(
                f"history has consecutive duplicate entry: {current!r}"
            )
            break
    return failures


def validate_history_content(path: Path, expected: str) -> list[str]:
    """Compares the complete history file with its expected text."""
    if not path.is_file():
        return []
    actual = path.read_text(encoding="utf-8")
    if actual == expected:
        return []
    diff = "".join(
        difflib.unified_diff(
            expected.splitlines(keepends=True),
            actual.splitlines(keepends=True),
            fromfile="expected history",
            tofile="actual history",
        )
    )
    return [f"history content difference:\n{diff}"]


def validate_result(
    result: subprocess.CompletedProcess[str],
    script: Path,
    expected_exit: int,
) -> list[str]:
    """Checks one process result against its exit, stdout, and stderr files."""
    failures: list[str] = []
    if result.returncode != expected_exit:
        failures.append(
            f"exit code: expected {expected_exit}, got {result.returncode}"
        )
    output_companion = script.with_suffix(".out")
    if output_companion.is_file():
        expected_output = output_companion.read_text(encoding="utf-8")
        if result.stdout != expected_output:
            diff = "".join(
                difflib.unified_diff(
                    expected_output.splitlines(keepends=True),
                    result.stdout.splitlines(keepends=True),
                    fromfile="expected stdout",
                    tofile="actual stdout",
                )
            )
            failures.append(f"stdout difference:\n{diff}")
    error_companion = script.with_suffix(".err")
    if error_companion.is_file():
        expected_error = error_companion.read_text(encoding="utf-8").strip()
        if expected_error not in result.stderr:
            failures.append(
                f"stderr: expected substring {expected_error!r}, "
                f"got {result.stderr!r}"
            )
    if failures and result.stderr:
        failures.append(f"stderr:\n{result.stderr}")
    return failures


def run_test(mslang: Path, script: Path) -> tuple[bool, str]:
    """Runs one fixture and returns its pass status and failure details."""
    expected_exit = expected_exit_code(script)
    try:
        command = test_command(mslang, script)
    except ValueError as error:
        return False, str(error)
    stdin_companion = script.with_suffix(".stdin")
    input_data = (
        stdin_companion.read_text(encoding="utf-8")
        if stdin_companion.is_file()
        else None
    )
    stdin2_companion = script.with_suffix(".stdin2")
    input_data2 = (
        stdin2_companion.read_text(encoding="utf-8")
        if stdin2_companion.is_file()
        else None
    )
    history_companion = script.with_suffix(".history")
    expected_history = (
        history_companion.read_text(encoding="utf-8")
        if history_companion.is_file()
        else None
    )
    failures: list[str] = []
    environment_companion = script.with_suffix(".env")
    environment_lines = companion_lines(script, ".env")
    uses_temporary_dir = any(
        "{tmp}" in line for line in environment_lines
    )
    temporary_context = (
        tempfile.TemporaryDirectory(dir=REPO_ROOT / "build")
        if uses_temporary_dir
        else nullcontext()
    )
    with temporary_context as temp_dir:
        temporary_dir = Path(temp_dir) if temp_dir is not None else None
        try:
            overrides = fixture_environment(
                environment_companion,
                environment_lines,
                temporary_dir,
            )
        except ValueError as error:
            return False, str(error)
        environment = test_environment(overrides)
        history_setting = overrides.get("MSLANG_HISTORY")
        temp_text = str(temporary_dir) if temporary_dir is not None else None
        default_history = (
            temporary_dir / ".mslang_history"
            if temporary_dir is not None
            else None
        )
        uses_temp_home = temp_text is not None and any(
            overrides.get(key) == temp_text
            for key in ("HOME", "USERPROFILE")
        )
        history_path: Path | None = None
        check_disabled_history = False
        run_count = 1
        if history_setting:
            history_path = Path(history_setting)
            run_count = 2
        elif history_setting == "" and overrides.get("HOME") == temp_text:
            check_disabled_history = True
        elif history_setting is None and uses_temp_home:
            environment.pop("MSLANG_HISTORY", None)
            history_path = default_history
            run_count = 2

        for run_index in range(run_count):
            current_input = (
                input_data2
                if run_index == 1 and input_data2 is not None
                else input_data
            )
            result = subprocess.run(
                command,
                input=current_input,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                check=False,
                cwd=REPO_ROOT,
                env=environment,
            )
            run_failures = validate_result(result, script, expected_exit)
            if history_path is not None:
                run_failures.extend(validate_history(history_path))
                if expected_history is not None:
                    run_failures.extend(
                        validate_history_content(
                            history_path,
                            expected_history,
                        )
                    )
            if (
                check_disabled_history
                and default_history is not None
                and default_history.exists()
            ):
                run_failures.append(
                    f"disabled history file was created: {default_history}"
                )
            failures.extend(
                f"run {run_index + 1}: {failure}" for failure in run_failures
            )
    return not failures, "\n".join(failures)


def main(argv: list[str] | None = None) -> int:
    """Entry point; returns the process exit code."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--mslang",
        type=Path,
        default=None,
        help="path to the mslang interpreter binary",
    )
    parser.add_argument(
        "--filter",
        default="*.ms",
        help="glob filter for test scripts (default: *.ms)",
    )
    args = parser.parse_args(argv)

    tests = discover_tests(args.filter)
    if not tests:
        print("no tests found")
        return 0

    mslang = find_mslang_binary(args.mslang)
    if mslang is None:
        print(
            "error: mslang binary not found; build first or pass --mslang",
            file=sys.stderr,
        )
        return 1

    failed: list[Path] = []
    for script in tests:
        passed, details = run_test(mslang, script)
        relative = script.relative_to(REPO_ROOT)
        if passed:
            print(f"PASS {relative}")
        else:
            failed.append(script)
            print(f"FAIL {relative}")
            print(details, file=sys.stderr)

    print(f"{len(tests) - len(failed)} of {len(tests)} tests passed")
    return 0 if not failed else 1


if __name__ == "__main__":
    sys.exit(main())
