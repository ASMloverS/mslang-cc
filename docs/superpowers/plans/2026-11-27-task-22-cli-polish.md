# Task 22 CLI Polish Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver `-e`, script arguments, scriptable multiline REPL, expression echo with `_`, and bounded persistent history without changing default script semantics.

**Architecture:** Keep CLI policy in `src/cli/main.c`, REPL state in `src/cli/ms_repl.c`, and terminal differences in `src/platform/ms_terminal.c`. Add an internal flags-aware evaluation entry and implement the existing `MS_OP_PRINT_EXPR`; public evaluation remains unchanged.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-27-task-22-cli-polish-design.md`

**Worktree:** `.worktrees/task-22-cli-polish`; branch `task-22-cli-polish`.

**Baseline:** Windows MSVC Debug: 18/18 CTests and 230/230 scripts pass at `a6daeb1`.

---

## File map

- Modify `run_tests.py`: `.stdin`, `.cliargs`, `.env`, isolated two-run history checks.
- Modify `src/cli/main.c`: option parsing, mode dispatch, placeholder `os["args"]`.
- Create `src/cli/ms_repl.{c,h}`: input accumulation, lexer completeness, evaluation loop, history.
- Create `src/platform/ms_terminal.{c,h}`: terminal query only.
- Modify `src/vm/ms_eval.c`, `src/vm/ms_state_internal.h`: internal flags-aware evaluation.
- Modify `src/vm/ms_vm.c`: `MS_OP_PRINT_EXPR` execution.
- Modify `CMakeLists.txt`: CLI and platform source wiring, private CLI include path.
- Create `tests/ms/cli/`: CLI and REPL fixtures with companion files.
- Modify `docs/tasks/22-cli-polish.md`, `docs/tasks/README.md`, and this plan: completion and verification records.

Run all commands from the Worktree root. Configure static Debug in `build/`, static Release in `build/release/`, and shared Debug in `build/shared/`; all outputs stay below `build/`.

### Task 1: Add the test-driver companions and failing acceptance suite

**Files:**
- Modify: `run_tests.py`
- Create: `tests/ms/cli/*.ms` and `.stdin`/`.cliargs`/`.env`/`.out`/`.exit`/`.err` companions

- [x] **Step 1: Extend the test driver**

Add `shlex` and `tempfile` imports. Add fully annotated helpers with these contracts:

```python
def companion_lines(script: Path, suffix: str) -> list[str]:
    """Returns non-empty companion lines without line endings."""

def test_command(mslang: Path, script: Path) -> list[str]:
    """Uses .cliargs when present, no script for .stdin, otherwise script path."""

def test_environment(script: Path, temporary: str) -> tuple[dict[str, str], str | None]:
    """Merges .env KEY=VALUE entries, expands {tmp}, returns history path."""

def validate_history(path: Path) -> list[str]:
    """Checks non-empty, <=1000 entries, and no consecutive duplicates."""
```

Use `shlex.split(line)` per `.cliargs` line, `cwd=REPO_ROOT`, inherited environment, and `.stdin` text as `input=`. When `.env` uses `{tmp}`, create `TemporaryDirectory(dir=REPO_ROOT / "build")` and clean up. A non-empty `MSLANG_HISTORY` selects a two-run custom-path check; an empty value selects a one-run check that no default history appears; an otherwise unset override with temporary HOME/USERPROFILE selects a two-run default-path check. Preserve existing `.out`, `.err`, and `.exit` checks on every run.

- [x] **Step 2: Add eval, option, and argument fixtures**

Create empty placeholder `.ms` files with `pass` where `.cliargs` replaces execution. Use these exact invocations and expectations:

```text
eval_basic:       -e '1 + 1; print(1 + 1)'                 stdout "2\n", exit 0
eval_syntax:      -e 'func ('                              exit 2, stderr "<command-line>"
eval_runtime:     -e 'assert(false)'                       exit 1
eval_missing:     -e                                       exit 64
cli_unknown:      --unknown                                exit 64
cli_help:         --help                                   exit 0, stdout contains usage forms
cli_version:      --version                                stdout "mslang 0.1.0\n"
test_command:     test ./...                               exit 64, stderr "not supported yet"
eval_args:        -e 'assert(os["args"][0] == "-e"); assert(os["args"][1] == "alpha"); assert(os["args"][2] == "beta gamma"); print("eval args ok")' alpha "beta gamma"
```

`script_args.ms` must assert a four-element list equal to `tests/ms/cli/script_args.ms`, `alpha`, `beta gamma`, `-x`, then print `script args ok`; its `.cliargs` is:

```text
tests/ms/cli/script_args.ms alpha "beta gamma" -x
```

For exact stdout fixtures use `.out`; for required diagnostics use substring `.err`. `cli_help` can use an `.out` containing the full new usage text:

```text
usage: mslang [-e <snippet> [args...] | <script.ms> [args...]]
       mslang [--version | --help]
```

- [x] **Step 3: Add REPL fixtures**

Create these exact stdin sequences and expected stdout:

```text
repl_smoke:       "1 + 1\nprint(\"hi\")\n"                 "2\nhi\n"
repl_multiline:   "[\n1,\n2,\n]\nprint(\n\"call\"\n)\n"     "[1, 2]\ncall\n"
repl_underscore:  "1 + 2\n_ * 10\nprint(\"nil\")\n_\n_ = 7\n_ + 1\n"
                  "3\n30\nnil\n30\n8\n"
repl_recovery:    "1 +\nunknown_name\nprint(\"recovered\")\n42\n"
                  "recovered\n42\n", exit 0
repl_abort:       "\"unterminated\n}\nprint(\"after\")\n"   "after\n", exit 0
repl_eof:         "[\n1"                                   empty stdout, exit 0
repl_args:        "assert(os[\"args\"][0] == \"\")\nprint(\"repl args ok\")\n"
                  "repl args ok\n"
```

Extend `repl_multiline` with a dict and nested list/dict input, adding their normal `print` representations to `.out`. These fixtures specifically verify that unclosed delimiters continue but unclosed strings and negative depth do not.

- [x] **Step 4: Add persistent history fixture**

`repl_history.env` contains `MSLANG_HISTORY={tmp}/history.txt`. Its stdin contains expressions `0` through `1000`, one per line, followed by a duplicate `1000`; no `.out` is needed. The two-run driver check verifies 1000-entry truncation, consecutive deduplication, saving, and reloading. Generate the exact source with:

```bash
python -c 'from pathlib import Path; Path("tests/ms/cli/repl_history.stdin").write_text("".join(f"{i}\n" for i in range(1001)) + "1000\n", encoding="utf-8", newline="\n")'
```

Add `repl_history_default` with stdin `print("default")\n`, stdout `default\n`, and `.env` entries `HOME={tmp}` and `USERPROFILE={tmp}`; the driver validates `{tmp}/.mslang_history` after two runs. Add `repl_history_disabled` with stdin `print("disabled")\n`, stdout `disabled\n`, and `.env` entries `MSLANG_HISTORY=` and `HOME={tmp}`; the driver asserts that `{tmp}/.mslang_history` does not exist.

- [x] **Step 5: Run the suite and confirm expected red behavior**

Run:

```bash
cmake --build build
python run_tests.py --filter "cli/*.ms"
```

Expected: existing binary still builds; `-e`, args, REPL, help, and history fixtures fail because the current CLI only accepts one script path. Record the first diagnostic. Do not add placeholder globals or fake output.

- [x] **Step 6: Commit test infrastructure and acceptance fixtures**

```bash
git add run_tests.py tests/ms/cli
git commit -m "✅ test(cli): add task 22 acceptance fixtures"
```

### Task 2: Implement option parsing, `-e`, and placeholder args

**Files:**
- Modify: `src/cli/main.c`
- Test: `tests/ms/cli/{eval_*,cli_*,script_args,test_command}*`

- [x] **Step 1: Add the options model and parser**

Use the existing exit constants and this internal model:

```c
typedef enum {
  MS_CLI_MODE_REPL,
  MS_CLI_MODE_SCRIPT,
  MS_CLI_MODE_EVAL,
  MS_CLI_MODE_VERSION,
  MS_CLI_MODE_HELP
} MsCliMode;

struct MsCliOptions {
  MsCliMode mode;
  const char* source;
  int argsIndex;
  int argsCount;
};
```

`msCliParseArgs` returns a mode for successful parsing and `-1` for a usage error. `--help` and `--version` reject trailing arguments. `-e` requires `argv[2]`; all later items are args. A first `test` positional prints the task 34 stub. Any other leading `-` option is an error. A script consumes the remaining argv without further option parsing.

- [x] **Step 2: Add common error reporting and evaluation dispatch**

Keep `resultExitCode`; add a helper that takes the current error with `msErrorGet`, writes its string to stderr, and leaves the state clear. EVAL calls:

```c
MsResult result = msEvalStringAs(L, opts.source, "<command-line>");
```

SCRIPT retains the existing file preflight and `msEvalFile`. HELP prints the exact usage to stdout; VERSION preserves `mslang 0.1.0` output. REPL dispatch remains a stub returning usage only until Task 3, so do not run REPL fixtures in this task's green command.

- [x] **Step 3: Construct `os["args"]` with root discipline**

Implement `static MsResult msCliExposeArgs(...)`. Use `msNewList`, `msNewString`, `msListAppend`, `msNewDict`, `msDictSet`, and `msSetGlobal`. Root the list and dict for their whole lifetimes; root each newly created string/key before the next allocating API. Select `args[0]` from the mode and append `argv[argsIndex..]`. On every failure pop exactly the roots pushed and return `MS_ERROR_OOM` while the state retains its diagnostic.

- [x] **Step 4: Build and run focused green/regression tests**

```bash
cmake --build build
python run_tests.py --filter "cli/eval_*.ms"
python run_tests.py --filter "cli/cli_*.ms"
python run_tests.py --filter "cli/script_args.ms"
python run_tests.py --filter "cli/test_command.ms"
ctest --test-dir build --output-on-failure
```

Expected: all selected non-REPL fixtures pass; all existing CTests except the aggregate script test's expected new REPL failures pass. Run the full script driver only to confirm remaining failures are exclusively REPL/history fixtures.

- [x] **Step 5: Commit CLI execution support**

```bash
git add src/cli/main.c
git commit -m "✨ feat(cli): add eval mode and script arguments"
```

### Task 3: Implement REPL input, multiline evaluation, and `_`

**Files:**
- Create: `src/cli/ms_repl.{c,h}`, `src/platform/ms_terminal.{c,h}`
- Modify: `src/cli/main.c`, `src/vm/ms_eval.c`, `src/vm/ms_state_internal.h`, `src/vm/ms_vm.c`, `CMakeLists.txt`
- Test: non-history `tests/ms/cli/repl_*`

- [x] **Step 1: Add self-contained REPL and terminal interfaces**

Use the required guard and public shapes from the task document:

```c
void msReplInit(struct MsRepl* repl, MsState* L, FILE* in, FILE* out,
    const struct MsReplConfig* config);
void msReplDestroy(struct MsRepl* repl);
int msReplRun(struct MsRepl* repl);
```

`msPlatformIsTerminal(FILE* file)` returns false for NULL and otherwise uses `_isatty(_fileno(...))` on Windows or `isatty(fileno(...))` elsewhere. Keep all platform conditionals in `ms_terminal.c`. Add `src/` privately to the CLI include path and add REPL/terminal sources to `mslang-cli`.

- [x] **Step 2: Add flags-aware internal evaluation**

Declare and implement:

```c
MsResult msEvalSourceWithFlags(
    MsState* L, const char* source, size_t sourceLen, const char* chunkName, uint32_t flags);
```

Move the existing body there and pass `flags` to `msCompilerInit`. Keep `msEvalSource` as a wrapper passing `MS_COMPILE_DEFAULT`; all public API behavior stays unchanged. REPL calls the new function with `MS_COMPILE_REPL` and chunk `<repl>`.

- [x] **Step 3: Implement `MS_OP_PRINT_EXPR`**

Check stack underflow. Leave the value on the stack during allocation, return immediately for nil after popping, and for other values:

```c
struct MsObject* value = co->stack[co->stackTop - 1];
struct MsString* name = msStringFromCStr(&L->heap, "_");
struct MsObject* text = msObjectStr(L, value);
```

Root `name` and `text` across subsequent operations, call `msStateSetGlobal`, write the string bytes and newline with `fwrite`, and pop the expression value on every successful path. Raise a runtime error on output failure. Include `vm/ms_builtin.h` and `object/ms_string.h` as required.

- [x] **Step 4: Implement dynamic input and lexer completeness**

Use a 4096-byte `fgets` chunk and `msAlloc/msRealloc/msFree` for accumulation. Append until newline or EOF; at EOF evaluate any remaining buffer once even if delimiters are open. `msReplInputComplete` returns `MsResult` plus a bool out-parameter, initializes a temporary diag list, scans tokens, and returns complete on any diagnostic or negative depth. Only positive depth at lexer EOF continues.

Skip evaluation for pure whitespace. For each non-empty complete input, print the error through the CLI-independent REPL helper, continue after syntax/runtime errors, and return 3 after OOM. Interactive prompts come only from `msPlatformIsTerminal(in) && msPlatformIsTerminal(out)`.

- [x] **Step 5: Wire no-argument mode and run focused tests**

Initialize the REPL config with `>>> `, `... `, history limit 1000, and NULL history path for this task. Destroy the REPL before closing the state. Run:

```bash
cmake --build build
python run_tests.py --filter "cli/repl_smoke.ms"
python run_tests.py --filter "cli/repl_multiline.ms"
python run_tests.py --filter "cli/repl_underscore.ms"
python run_tests.py --filter "cli/repl_recovery.ms"
python run_tests.py --filter "cli/repl_abort.ms"
python run_tests.py --filter "cli/repl_eof.ms"
python run_tests.py --filter "cli/repl_args.ms"
python run_tests.py --filter "cli/eval_basic.ms"
python run_tests.py --filter "smoke/*.ms"
```

Expected: all selected tests pass, `-e` still has no expression echo, and script behavior is unchanged.

- [x] **Step 6: Commit REPL execution**

```bash
git add CMakeLists.txt src/cli src/platform src/vm/ms_eval.c src/vm/ms_state_internal.h src/vm/ms_vm.c
git commit -m "✨ feat(cli): add multiline repl and expression echo"
```

### Task 4: Add bounded persistent history

**Files:**
- Modify: `src/cli/ms_repl.c`, `src/cli/main.c`
- Test: `tests/ms/cli/repl_history.*`

- [x] **Step 1: Resolve history configuration**

In the REPL module, resolve `MSLANG_HISTORY` first, including empty-string disable; otherwise try `HOME` then `USERPROFILE` and append `/.mslang_history`. Allocate the resolved path with `msAlloc`. Keep the supplied config history path authoritative when non-NULL. Wire main to pass NULL so environment resolution occurs in one place.

- [x] **Step 2: Implement bounded in-memory history**

Implement helpers to duplicate strings, append with consecutive deduplication, evict the oldest entry above `historyMax`, and free all entries. Add complete non-whitespace inputs before evaluation regardless of success. Loading uses the same append helper so files are normalized to the same cap/dedup rules.

- [x] **Step 3: Load and save without making I/O fatal**

Load at run start with `fopen(path, "rb")`; missing/unreadable files are ignored. Strip CRLF and append each line. Save with `fopen(path, "wb")` at EOF and write every entry plus `\n`; ignore open/write errors. Allocation failures return OOM. `msReplDestroy` releases buffer, path, history entries, and array.

- [x] **Step 4: Run history and complete CLI tests**

```bash
cmake --build build
python run_tests.py --filter "cli/repl_history.ms"
python run_tests.py --filter "cli/*.ms"
python run_tests.py
ctest --test-dir build --output-on-failure
```

Expected: history passes on both runs with at most 1000 non-consecutive-duplicate entries; all CLI and pre-existing scripts pass; all 18 CTests pass.

- [x] **Step 5: Commit persistent history**

```bash
git add src/cli/main.c src/cli/ms_repl.c
git commit -m "✨ feat(cli): persist bounded repl history"
```

### Task 5: Completion records, review, verification, and merge

**Files:**
- Modify: `docs/tasks/22-cli-polish.md`, `docs/tasks/README.md`, this plan
- Test: complete Debug, Release, shared Debug, and hygiene checks

- [x] **Step 1: Audit acceptance coverage and update records**

Compare every task 22 checkbox with source and fixtures. Confirm exact include guard, no new public evaluation API, all three args forms, no script/`-e` echo, nil preservation, EOF error recovery, history disable/path rules, and platform isolation. Mark completion only after local tests pass and explicitly leave Linux, macOS, and ASAN unverified.

- [x] **Step 2: Run final build and test matrix**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: all three configurations pass every CTest and script. Compile `src/cli/ms_repl.h` and `src/platform/ms_terminal.h` standalone with MSVC `/W4 /WX` from `build/`, using `/Fo` and `/Fd` below `build/`.

- [x] **Step 3: Perform specification and code review**

Review the complete diff from `a6daeb1`. Check argument boundaries, every root pop, GC reachability in PRINT_EXPR, stack deltas, EOF with partial input, lexer diag cleanup, long-line growth overflow, history cap/dedup/load/save, environment disable, stdout/stderr and exit codes. Fix each in-scope defect with a failing regression first, rerun affected suites, and commit using the prescribed gitmoji format. Run the requested code-review and simplification workflows after implementation stabilizes.

- [x] **Step 4: Commit completion records**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-27-task-22-cli-polish.md
git commit -m "📝 docs(cli): complete task 22"
```

- [x] **Step 5: Merge and clean up after verification**

From the main Worktree, confirm it is clean, merge `task-22-cli-polish` with a non-fast-forward merge commit named `🔧 chore(cli): merge task 22`, rerun Debug CTests/scripts and hygiene checks on `main`, then remove the task Worktree and delete the local branch. Do not push to a remote or delete any unrelated branch.

## Actual implementation and verification notes

- Tasks 1–4 were completed in the isolated Worktree. The main implementation commits are `d136a63` (acceptance fixtures), `84faf3b` (eval mode and script arguments), `4de3692` (multiline REPL and expression echo), and `3b13b79` (persistent history). Test-driver isolation and companion handling were hardened in `15b4811` and `65e4a58`.
- Review fixes preserved source newlines in `1d7e254`; hardened REPL I/O and VM re-entry in `acd34c8`, including refreshing `PRINT_EXPR` frames by index after allocations; and accepted automatic semicolons before multiline closing delimiters in `5ed9c22`. History allocation-capacity overflow was checked in `edd584f`, duplicate loading was prevented in `be9acc7`, and partially loaded history is cleared on OOM in `b9a7279`.
- Final acceptance audit confirmed all three execution modes, exact argument boundaries, no script/`-e` echo, lexer-driven multiline handling, negative-depth and EOF recovery, `_`/nil behavior, history cap/deduplication/load/save/default/disable paths, the required header guards, platform isolation, and alignment with task 07's `MS_COMPILE_REPL` and task 08's `MS_OP_PRINT_EXPR` contracts. No functional source was changed during finalization.
- Final fixes in `1726873` completed automatic-semicolon handling for multiline function parameters and imports, with `multiline_import` regression coverage. `65ded1e` added reversible single-line history encoding for backslash/LF/CR, decoding on load, `.stdin2`/`.history` driver support, and `repl_history_multiline` round-trip coverage. `f1d4dca` only simplified `ms_repl` state handling without behavior changes.
- Final Windows x64 MSVC 14.38.33130 review: static Debug (`/RTC1`), static Release, and shared Debug each passed **18/18 CTests**, **252/252 scripts**, and **22/22 focused CLI tests**. ASAN was disabled in all three configurations.
- `src/cli/ms_repl.h` and `src/platform/ms_terminal.h` each passed an actual standalone MSVC `/W4 /WX` compilation probe run from `build/`; temporary probe sources and objects were removed. `python tools/check_build_artifacts.py .` reported no artifacts outside `build/`, and `git diff --check` passed.
- Final acceptance follow-up also wrapped both overlong `run_tests.py` diagnostics without behavior or annotation changes and added English task 36 `os.args` migration notes to the three argument fixtures; no Python line exceeds 79 columns.
- Linux, macOS, and ASAN were not verified on this machine. `/RTC1` and the passing suites are not substitutes for ASAN or other-platform testing.
- The branch was merged into `main` with `88ddc07` (`🔧 chore(cli): merge task 22`). Post-merge Windows MSVC Debug verification passed **18/18 CTests** and **252/252 scripts**, followed by successful artifact and diff checks. The task branch and Worktree were removed after verification.
