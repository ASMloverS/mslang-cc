# Task 19 Standard Library fmt Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver the registered builtin `fmt` module, its three output functions, and the shared Unicode-aware formatting engine required by task 28.

**Architecture:** Add a public static module-registration API over the existing dict/C-function object model, root a module registry in `MsState`, and pre-bind `fmt` globally. Keep Go parsing and value rendering in `src/object/ms_format.*`, with `stdlib/fmt/` limited to argument validation and output. Reuse one internal str/repr implementation for builtins and `%v`.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-23-task-19-stdlib-fmt-design.md`

**Worktree:** `.worktrees/task-19-stdlib-fmt`; branch `task-19-stdlib-fmt`.

**Baseline:** Windows MSVC Debug: 18/18 CTests and 144/144 scripts pass.

---

## File map

- Create `include/mslang/module.h`, `src/api/ms_module.c`, `src/object/ms_module.{c,h}`: public definitions, registry operations, module object lifetime and lookup.
- Create `src/object/ms_str_op.{c,h}`: growable buffers and UTF-8 rune primitives shared with task 20.
- Create `src/object/ms_format.{c,h}`: `MsFormatSpec`, rendering engine, and Go directive parser.
- Create `stdlib/ms_stdlib.{c,h}`, `stdlib/fmt/ms_mod_fmt.{c,h}`: registration chain and three fmt wrappers.
- Modify `include/mslang/{mslang.h,object.h}`, `src/api/{ms_state.c,ms_object.c}`, `src/vm/{ms_state_internal.h,ms_function.h,ms_builtin.{c,h}}`: public surface, initialization, tags, shared representation protocol.
- Modify `src/object/{ms_class.c,ms_object.c}`, `src/gc/ms_gc.c`, `CMakeLists.txt`: attributes, traversal/size, registry root, build wiring.
- Create `tests/ms/stdlib/fmt/`: positive, exact-output, GC, and negative script fixtures.
- Modify `docs/tasks/19-stdlib-fmt.md`, `docs/tasks/README.md`, and this plan: completion and actual verification records.

Run all commands from the Worktree root. Configure Debug in `build/`, Release in `build/release/`, and shared Debug in `build/shared/`. All compiler outputs must remain below `build/`.

### Task 1: Static module registry and minimal fmt module

**Files:**
- Create: `include/mslang/module.h`, `src/api/ms_module.c`, `src/object/ms_module.{c,h}`, `stdlib/ms_stdlib.{c,h}`, `stdlib/fmt/ms_mod_fmt.{c,h}`
- Modify: `include/mslang/mslang.h`, `include/mslang/object.h`, `src/api/ms_state.c`, `src/api/ms_object.c`, `src/vm/ms_state_internal.h`, `src/vm/ms_function.h`, `src/object/ms_class.c`, `src/object/ms_object.c`, `src/gc/ms_gc.c`, `CMakeLists.txt`
- Test: `tests/ms/stdlib/fmt/module.ms`, `module_read_only.ms`, `module_read_only.exit`

- [x] **Step 1: Write failing module and literal-format scripts**

Create `module.ms` with real public behavior, including metadata and literal percent handling:

```ms
assert(fmt.__name__ == "fmt")
assert(fmt.__doc__ == "formatted output (printf/sprintf/fprintf)")
assert(hasattr(fmt, "sprintf"))
assert(fmt.sprintf("hello") == "hello")
assert(fmt.sprintf("100%%") == "100%")
print("module ok")
```

Create `module_read_only.ms` containing `fmt.extra := 1` and `module_read_only.exit` containing `1`. Add no `.out` files; the driver checks successful exit by default.

- [x] **Step 2: Verify the scripts fail before implementation**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
python run_tests.py --filter "stdlib/fmt/module*.ms"
```

Expected: both scripts exit 1 because global `fmt` is undefined. Record the first runtime diagnostic; do not add a global placeholder merely to change the failure.

- [x] **Step 3: Add public module types and module object infrastructure**

Define the public API in `module.h`, including `MS_API` and complete contracts:

```c
typedef MsObject* (*MsCFunction)(MsState* L, int64_t argc, MsObject** argv);
typedef struct {
  const char* name;
  MsCFunction func;
  const char* doc;
} MsMethodDef;
typedef struct {
  const char* name;
  const char* doc;
  const MsMethodDef* methods;
} MsModuleDef;
MS_API MsResult msRegisterModule(MsState* L, const MsModuleDef* def);
```

Include `module.h` from `mslang.h` and `vm/ms_function.h`; remove the old internal typedef. Append `MS_TYPE_MODULE` to public `MsTypeTag` and map internal `MS_TYPE_MODULE` to it in `msTypeOf`.

Implement the existing-tag module object with this layout and constructors:

```c
struct MsModule {
  struct MsObjectHeader header;
  struct MsString* name;
  struct MsDict* attrs;
};
MsObject* msModuleNew(MsState* L, const MsModuleDef* def);
MsObject* msModuleFind(MsState* L, const char* name);
```

Add `struct MsObject* builtinModules` to `MsState`, initialize it to an empty dict before builtins, and mark it in `msGcMarkRoots`. Mark `name` and `attrs` in `msObjTraverse`, and return `sizeof(struct MsModule)` from `msObjSize`. In all attribute paths (`msObjGetAttr`, `msObjHasAttr`, `msObjLoadMethod`), look up the dict by `MsString`; writes/deletes raise `AttributeError` instead of using the class-object error.

During module construction, save root depth, root the module and every newly created key/value across allocations, populate `__name__`, nullable `__doc__` as nil or str, and each method, then restore the exact depth on every exit. Reject null definitions, missing names/method tables, malformed sentinel entries, and duplicate module names without leaking roots.

- [x] **Step 4: Register fmt and implement only literal/`%%` formatting**

Add the registration chain after `msBuiltinRegisterAll(L)` in `msNewState`:

```c
MsResult msStdlibRegisterAll(MsState* L);
const MsModuleDef* mslangInit_fmt(void);
MsResult msFmtRegister(MsState* L);
```

`msFmtRegister` calls `msRegisterModule(L, mslangInit_fmt())`, finds the registered object, roots it, and binds it with `msSetGlobal`. For this task, `sprintf` accepts one or more arguments, requires a str format, copies literal bytes, converts `%%` to `%`, rejects any other directive with ValueError, and rejects extra arguments. Return the formatted str; printf/fprintf declarations must not be registered until their implementations exist.

Add all new sources to `MSLANG_SOURCES` and add the source-root private include path needed by `#include "stdlib/ms_stdlib.h"`. Apply the same include path to `mslang_test_internal` when shared tests are enabled.

- [x] **Step 5: Run focused and regression tests**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/module*.ms"
ctest --test-dir build --output-on-failure
```

Expected: `module.ms` passes, `module_read_only.ms` exits 1 with AttributeError, and all 18 existing CTests plus new script cases pass.

- [x] **Step 6: Commit module infrastructure**

```bash
git add CMakeLists.txt include/mslang src/api src/object src/vm src/gc stdlib tests/ms/stdlib/fmt
git commit -m "✨ feat(stdlib): add builtin module registry"
```

### Task 2: Shared buffers, UTF-8, representation protocol, and string verbs

**Files:**
- Create: `src/object/ms_str_op.{c,h}`, `src/object/ms_format.{c,h}`, `tests/ms/stdlib/fmt/sprintf_verbs.ms`, `sprintf_flags.ms`, `matrix.ms`
- Modify: `src/vm/ms_builtin.{c,h}`, `stdlib/fmt/ms_mod_fmt.c`, `CMakeLists.txt`
- Test: the three new scripts and existing class/container fixtures

- [x] **Step 1: Add failing string and representation cases**

In `sprintf_verbs.ms`, cover literal values and the str invariant:

```ms
values := [0, 1.5, true, nil, "text", [1, "x"], {"a": 1}]
for i := 0; i < len(values); i++ {
    value := values[i]
    assert(fmt.sprintf("%v", value) == str(value))
}
assert(fmt.sprintf("%s", "text") == "text")
print("sprintf verbs ok")
```

In `matrix.ms`, define one class with `__str__`, one with only `__repr__`, and one with neither. Assert `%v` output, `__str__` precedence, default representation, and width/precision applied after conversion. In `sprintf_flags.ms`, add:

```ms
assert(fmt.sprintf("[%8s]", "ab") == "[      ab]")
assert(fmt.sprintf("[%-8s]", "ab") == "[ab      ]")
assert(fmt.sprintf("%.2s", "中文x") == "中文")
assert(fmt.sprintf("[%5s]", "中文") == "[   中文]")
```

Use the repository's existing numeric `for` syntax; do not introduce `for-in` or another language feature in fmt fixtures.

- [x] **Step 2: Verify the new cases are red**

Run `python run_tests.py --filter "stdlib/fmt/*.ms"`.

Expected: `%v`, `%s`, width, precision, and instance cases fail with unknown-verb ValueError; the literal module tests remain green. Record one representative failure.

- [x] **Step 3: Implement buffer and UTF-8 primitives**

Create the exact shared declarations:

```c
struct MsStrBuf { char* data; size_t len; size_t cap; };
struct MsStrSlice { const char* data; size_t len; };
void msStrBufInit(struct MsStrBuf* buf);
void msStrBufFree(struct MsStrBuf* buf);
MsResult msStrBufPut(struct MsStrBuf* buf, const char* data, size_t len);
MsResult msStrBufPutRune(struct MsStrBuf* buf, uint32_t rune);
int msUtf8DecodeRune(const char* p, size_t len, uint32_t* runeOut);
int msUtf8EncodeRune(uint32_t rune, char* out);
size_t msUtf8RuneCount(const char* s, size_t len);
size_t msUtf8ByteToRuneIndex(const char* s, size_t len, size_t byteOff);
```

Check `len + required`, capacity multiplication, and rune bounds before writing. Reject overlong encodings, surrogates, truncated sequences, and values above `U+10FFFF`; valid input remains the caller contract, but decoders must fail safely. Buffer functions return `MS_ERROR_OOM` on allocation failure and leave ownership with the caller.

- [x] **Step 4: Extract str/repr and implement `%v`/`%s` through the engine**

Expose internal entry points from `ms_builtin.h`:

```c
struct MsObject* msObjectStr(MsState* L, struct MsObject* value);
struct MsObject* msObjectRepr(MsState* L, struct MsObject* value);
```

Move the existing writer/buffer implementation behind them. For user instances, look up `__str__` then `__repr__` with `msClassFindMethod`, call with the instance as the sole argument, require a str result, and otherwise preserve the existing `<Name instance>` representation. Route builtin `str` and `print` through `msObjectStr` so the parity assertion is structural.

Define all fields of `struct MsFormatSpec` exactly as the design specifies. Implement `msFormatSpecInit` and `msFormatValue`; this task wires default/`s` string rendering, code-point precision, `<`, `>`, `^`, fill runes, and width. Reject integer-only precision, invalid sign/alternate modifiers on strings, and `=` alignment on non-numerics with ValueError. Extend `msFormatGo` to parse flags, bounded decimal width/precision, `v`, and `s`, while preserving literal/`%%` behavior and exact argument counts.

- [x] **Step 5: Run string, representation, and regression tests**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/*.ms"
python run_tests.py --filter "class/*.ms"
python run_tests.py --filter "containers/*.ms"
```

Expected: all selected scripts pass; default outputs in existing fixtures are unchanged.

- [x] **Step 6: Commit shared string formatting**

```bash
git add CMakeLists.txt src/object/ms_str_op.* src/object/ms_format.* src/vm/ms_builtin.* stdlib/fmt tests/ms/stdlib/fmt
git commit -m "✨ fmt(format): render strings and representations"
```

### Task 3: Numeric verbs, flags, and full shared rendering pipeline

**Files:**
- Modify: `src/object/ms_format.{c,h}`, `tests/ms/stdlib/fmt/sprintf_verbs.ms`, `sprintf_flags.ms`, `matrix.ms`
- Test: the three scripts

- [x] **Step 1: Add failing numeric and modifier assertions**

Extend `sprintf_verbs.ms` with positive and negative values:

```ms
assert(fmt.sprintf("%d %d %d", -42, 0, 42) == "-42 0 42")
assert(fmt.sprintf("%x %o %b", 255, 8, 5) == "ff 10 101")
assert(fmt.sprintf("%x", -255) == "-ff")
assert(fmt.sprintf("%f", 1.5) == "1.500000")
assert(fmt.sprintf("%.2f", 3.14159) == "3.14")
assert(fmt.sprintf("%f %d %f", 2, true, false) == "2.000000 1 0.000000")
```

Extend `sprintf_flags.ms` with signs, prefixes, zero padding, `%.f`, and `0` plus `-`:

```ms
assert(fmt.sprintf("%08d", -42) == "-0000042")
assert(fmt.sprintf("%+d|% d", 7, 7) == "+7| 7")
assert(fmt.sprintf("%#x|%#o|%#b", 255, 8, 5) == "0xff|0o10|0b101")
assert(fmt.sprintf("%.f", 1.6) == "2")
assert(fmt.sprintf("%-08d", 42) == "42      ")
```

Add `%v` parity for floats, int-to-float conversion, and bool-to-integer conversion in `matrix.ms`.

- [x] **Step 2: Verify numeric tests fail**

Run `python run_tests.py --filter "stdlib/fmt/*.ms"`.

Expected: directives containing `d`, `f`, `x`, `o`, or `b` fail as unknown verbs before implementation.

- [x] **Step 3: Implement integer and floating rendering**

Implement one unsigned-magnitude conversion helper for bases 2, 8, 10, and 16. Compute magnitude without overflowing on `INT64_MIN`:

```c
uint64_t magnitude = value < 0 ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;
```

Add sign and `0x`/`0o`/`0b` handling, uppercase `X`, and precision rejection for all integer verbs. Use `snprintf` with dynamically measured output for `e`, `E`, `f`, `F`, `g`, `G`, and percent rendering; default `f` precision is 6, `%.f` is 0, and alternate form forces a decimal point. The Go parser accepts only lowercase `f`, while the engine retains the other task-28 types.

Apply the five-stage pipeline to every value: base text, sign/prefix, precision, then width/alignment. Implement `=` after sign/prefix, numeric zero padding, centered padding with any extra rune on the right, and string zero padding only when `-` is absent. Convert int/bool to double for float verbs and reject all matrix-forbidden combinations with ValueError.

- [x] **Step 4: Run numeric and complete script tests**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/*.ms"
python run_tests.py
```

Expected: fmt tests pass and every pre-existing script remains green.

- [x] **Step 5: Commit numeric rendering**

```bash
git add src/object/ms_format.* tests/ms/stdlib/fmt
git commit -m "✨ fmt(format): add numeric verbs and flags"
```

### Task 4: Bool, quoted string, pointer verbs, and format errors

**Files:**
- Modify: `src/object/ms_format.c`, `tests/ms/stdlib/fmt/sprintf_verbs.ms`
- Create: `tests/ms/stdlib/fmt/errors_format_*.ms` and matching `.exit` files; `errors_type_*.ms` and matching `.exit` files for value/verb mismatches
- Test: all fmt scripts

- [x] **Step 1: Add failing verb and negative fixtures**

Add positive assertions:

```ms
assert(fmt.sprintf("%t %t", true, false) == "true false")
assert(fmt.sprintf("%q", "a\n\"\\") == "\"a\\n\\\"\\\\\"")
assert(fmt.sprintf("%q", "中") == "\"中\"")
pointer := fmt.sprintf("%p", values)
assert(fmt.sprintf("%.2s", pointer) == "0x")
assert(pointer == fmt.sprintf("%p", values))
```

Include explicit `\x01` and `\x7f` quote cases and non-ASCII preservation.

Create one script per first failure: unknown `%z`, closed-set `%g` and `%X`, modified `%%`, width and precision above `INT32_MAX`, too few arguments, too many arguments, non-str format, `%d` on str, `%f` on str, `%t` on int, `%q` on int, and precision on an integer verb. Every companion `.exit` contains `1`; add `.err` with the required `ValueError:` or `TypeError:` category where the driver should lock diagnostics.

- [x] **Step 2: Verify positive verbs are red and current errors are categorized**

Run `python run_tests.py --filter "stdlib/fmt/*.ms"`.

Expected: `%t`, `%q`, and `%p` positive cases fail. Any negative case failing for the wrong reason or error category must be fixed before continuing; missing error fixtures are not considered passing coverage.

- [x] **Step 3: Implement desugaring and close parser gaps**

For `%t`, require bool and render `true`/`false` through a string spec. For `%q`, require str and append a quoted temporary buffer: use named escapes for backslash, quote, newline, tab, and carriage return; lowercase `\xHH` for bytes below `0x20` and `0x7f`; preserve other UTF-8 bytes. Box the temporary text, root it, apply the engine, restore roots, and free the buffer.

For `%p`, format `(uintptr_t)value` as lowercase hexadecimal with `0x`, then use string modifiers. Keep `%v`, `%s`, `%d`, `%f`, `%x`, `%o`, `%b`, `%q`, `%t`, `%p`, and `%%` as the only Go verbs. Reject dangling `%`, empty or overflowing modifiers, any modifier on `%%`, unknown verbs, and argument-count mismatches with ValueError.

- [x] **Step 4: Run all positive and negative fmt tests**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/*.ms"
```

Expected: all fmt scripts pass with their expected exit codes and error categories.

- [x] **Step 5: Commit remaining verbs and validation**

```bash
git add src/object/ms_format.c tests/ms/stdlib/fmt
git commit -m "✨ fmt(format): add quote bool and pointer verbs"
```

### Task 5: printf, fprintf, GC pressure, and public registration coverage

**Files:**
- Modify: `stdlib/fmt/ms_mod_fmt.c`, `examples/embed_demo.c`, `tests/fixtures/embed_demo.out`
- Create: `tests/ms/stdlib/fmt/printf.ms`, `printf.out`, `fprintf.ms`, `gc_pressure.ms`, Writer error fixtures and companions
- Test: fmt scripts, embed CTests, full CTest suite

- [x] **Step 1: Add failing output and GC fixtures**

Create `printf.ms`:

```ms
count := fmt.printf("A%d", 1)
assert(count == 2)
print("B")
print("printf ok")
```

Create `printf.out` containing exactly `A1B\nprintf ok\n`. Create `fprintf.ms` with a Writer class whose `write(s)` appends to a field, increments a call counter, and returns `len(s)`; assert `fmt.fprintf(writer, "%d-%s", 1, "a") == 3`, accumulated text `1-a`, and exactly one call.

Add Writer negative scripts for a missing `write` attribute and non-int return, each exiting 1 with TypeError. Add `gc_pressure.ms` that repeatedly formats long strings, quoted values, numbers, and a Writer result in a loop large enough to trigger automatic GC, then checks `fmt.__name__` and callable behavior afterward.

Extend `examples/embed_demo.c` with an empty embedded module definition, register it under a unique name, and assert duplicate registration returns `MS_ERROR_RUNTIME`. Clear that expected error, evaluate `assert(fmt.sprintf("%d", 7) == "7")` to prove the existing registry still works, and keep existing output unchanged except for one final `module api ok` line recorded in `embed_demo.out`.

- [x] **Step 2: Verify output tests fail before wrappers exist**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/*.ms"
ctest --test-dir build -R "embed-demo" --output-on-failure
```

Expected: fmt reports missing printf/fprintf attributes, and the embed test fails its new output comparison until the example flow is added. The public registration API itself is already present from Task 1.

- [x] **Step 3: Implement the two output sinks**

Share one format-buffer helper among all three wrappers. `printf` checks the complete `fwrite` result, raises RuntimeError on a short write, and returns `msNewInt(L, (int64_t)buf.len)`. `fprintf` validates `argc >= 2`, uses `argv[1]` as format, roots the boxed result, calls `msCallMethod(L, writer, "write", 1, &text)`, restores roots, requires an int result, and returns that exact object/value without converting the reported count.

Register `printf` and `fprintf` in `fmtMethods`. Free the buffer and restore root depth on every success/error path. Do not add a newline, implicit flush, extra Writer calls, or `fmt.print`/`fmt.println`.

- [x] **Step 4: Run output, GC, embedding, and full Debug tests**

Run:

```bash
cmake --build build
python run_tests.py --filter "stdlib/fmt/*.ms"
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: all fmt and existing scripts pass, both embed tests match exact stdout, and all CTests pass with no root-depth leaks or invalid frees.

- [x] **Step 5: Commit output sinks and integration coverage**

```bash
git add stdlib/fmt examples tests/fixtures tests/ms/stdlib/fmt
git commit -m "✨ feat(stdlib): write formatted output and writers"
```

### Task 6: Completion records, review, and final verification

**Files:**
- Modify: `docs/tasks/19-stdlib-fmt.md`, `docs/tasks/README.md`, this plan
- Test: complete Debug, Release, and shared suites

- [x] **Step 1: Audit acceptance coverage and update records**

Compare every task 19 acceptance item with source and fixtures. Confirm exact include guards, self-contained headers, no `fmt.print*`, no `s.format`, closed Go verbs, code-point semantics, module read-only behavior, and root restoration. Mark the task and index complete only after local tests pass. Record actual test totals and explicitly leave Linux, macOS, and ASAN unverified rather than weakening their acceptance wording.

- [x] **Step 2: Run final Debug, Release, shared, and hygiene checks**

Run:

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

Expected: every build and test passes; artifact checking passes; status contains only intended source/document changes. Debug uses the project's existing MSVC runtime checks, and Release/shared outputs stay in their designated subdirectories.

- [x] **Step 3: Perform specification and code review**

Review the complete diff from `c87b0c1`. Check public argument validation, duplicate registration, module attr behavior, every allocation/root path, signed integer minima, float formatting length arithmetic, UTF-8 truncation boundaries, huge width/precision handling, exact output, Writer calls, and shared exports. Fix each in-scope defect with a failing regression first, rerun affected suites, and commit fixes using the prescribed gitmoji format.

- [x] **Step 4: Commit completion records**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-23-task-19-stdlib-fmt.md
git commit -m "📝 docs(fmt): complete task 19"
```

- [x] **Step 5: Merge and clean up after controller review**

From the main Worktree, confirm it is clean, merge `task-19-stdlib-fmt` with a non-fast-forward merge commit named `🔧 chore(fmt): merge task 19`, rerun Debug CTests/scripts and hygiene checks on `main`, then remove the task Worktree and delete the local branch. Do not push to a remote or delete any unrelated branch.

## Actual implementation and verification notes

- Task 6 Steps 1–4 were completed in the isolated Worktree. The complete implementation diff from `c87b0c1`, all fmt fixtures, public argument validation, module attributes, GC rooting, numeric and UTF-8 boundaries, output sinks, and shared exports were reviewed. Six new headers also passed standalone MSVC `/W4 /WX` compilation probes.
- `3d28b88` adds explicit `AttributeError` coverage for both module assignment and deletion. No fmt implementation defect was found during the review.
- The first shared Debug CTest run exposed a pre-existing allocator-layout assumption in `Vm.PushFrameGrowsScratchWithAliasedArguments`: CRT `realloc` may grow a block in place. `93d160a` removes only the pointer-change assertion while retaining capacity and aliased-argument checks; the test then passed 84/84 and 20 additional consecutive runs.
- Final Windows x64 MSVC 14.38.33130 results: static Debug (`/RTC1`), static Release, and shared Debug each configured and built successfully, with **18/18 CTests** and **170/170 scripts** in every configuration. The final focused Debug fmt run passed **26/26**.
- `python tools/check_build_artifacts.py .` reported no artifacts outside `build/`, and `git diff --check` passed.
- Linux, macOS, and ASAN were not verified on this machine. The branch was merged into `main` with `🔧 chore(fmt): merge task 19`. Post-merge Windows MSVC Debug verification passed **18/18 CTests** and **170/170 scripts**, followed by successful artifact and diff checks. The task branch and Worktree were removed.
