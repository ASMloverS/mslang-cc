# Task 18 C API Foundation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver the complete v0.1 public C API and a linked embedding example that executes scripts, exchanges objects, calls functions, handles errors, and survives explicit GC.

**Architecture:** Add an `src/api/` adapter layer over the existing object, VM, and GC modules. Migrate existing public-named functions into that layer, separate public `MsTypeTag` from internal `MsObjTag`, and expose only two new internal execution/call helpers rather than duplicating runtime logic.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, `ms_test.h`, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-21-task-18-c-api-foundation-design.md`

**Worktree:** `.worktrees/task-18-c-api-foundation`; branch `task-18-c-api-foundation`.

**Baseline:** Windows MSVC Debug: 15/15 CTests and 142/142 scripts pass.

## Actual implementation and verification notes

- The eight public headers contain 52 `MS_API` function declarations, each with exactly one implementation. Public wrappers are thin adapters over the existing object, container, VM, and GC machinery; source evaluation and callable execution remain shared internal pipelines. `module.h`, `ctype.h`, and constructors delayed to later tasks are absent.
- The error slot preserves arbitrary `MsObject` instances by identity, while OOM is represented by `MS_ERROR_OOM` with a null error object. The pure `msTypeOf` query intentionally maps null and unsupported internal tags to the `MS_TYPE_NIL` sentinel because it cannot report an error through a state.
- `tests/run_embed_test.py` checks the exact embed wrapper exit code, stdout, and empty stderr for both embedded-source and file execution. Static and shared builds compile the external embed consumer, and shared `test_c_api` consumes the public DLL through `MS_API` rather than the internal static test library.
- Shared call validation now receives the public operation name, so invalid `msCallMethod` arguments identify `msCallMethod()` without changing call semantics. The focused regression failed before the correction and passes afterward.
- Windows x64, MSVC 14.38.33130: static Debug (`/RTC1`), static Release, and shared Debug builds each pass 18/18 CTests and 144/144 scripts. Each CTest total includes `embed-demo` and `embed-demo-file`; `test_c_api` contains 14 tests. `python tools/check_build_artifacts.py .` and `git diff --check` pass.
- Linux, macOS, and ASAN were not built or run on this host. The controller owns the final whole-implementation review, merge, and worktree cleanup; this task does not perform them.

---

## File map

- Create `src/api/ms_state.c`, `ms_object.c`, `ms_container.c`, `ms_call.c`, `ms_error.c`, `ms_gc.c`: public API adapters grouped by header.
- Create `include/mslang/mslang.h`, `call.h`, `gc.h`; modify the other public headers and `version.h.in`: complete self-contained v0.1 declarations and `MS_API`.
- Modify `src/vm/ms_eval.c`, `ms_vm.{h,c}`, `ms_state_internal.h`, `ms_state.c`: shared source evaluator, callable entry, and internal state/error support.
- Modify `src/object/ms_object.{h,c}`, `ms_string.h`, `ms_list.c`, `ms_dict.c`, `ms_class.c`, `ms_operator.c`, `src/vm/ms_function.c`, affected tests: internal tag/length renames and removal of migrated public wrappers.
- Create `tests/c/test_c_api.c`: public API unit/integration coverage.
- Replace `examples/embed_demo.c`; create `tests/fixtures/embed_fib.ms` and `tests/ms/c_api/` fixtures.
- Modify `CMakeLists.txt`: API sources, tests, shared-library export definitions, and embed tests.
- Modify `docs/tasks/18-c-api-foundation.md`, `docs/tasks/README.md`, and this plan: delivered behavior and actual verification.

Run commands from the Worktree root. Debug output stays in `build/`; Release and shared output stay below `build/`. Do not claim Linux, macOS, or ASAN verification on this host.

### Task 1: Public headers, state lifecycle, evaluation, and globals

**Files:**
- Create: `include/mslang/mslang.h`, `include/mslang/call.h`, `include/mslang/gc.h`, `src/api/ms_state.c`, `src/api/ms_gc.c`, `tests/c/test_c_api.c`
- Modify: `include/mslang/version.h.in`, `state.h`, `object.h`, `container.h`, `error.h`, `CMakeLists.txt`, `src/vm/ms_eval.c`, `src/vm/ms_state.c`, `src/object/ms_object.{h,c}`, `src/object/ms_string.h`, all internal `msStringLen` callers
- Test: `tests/c/test_c_api.c`

- [x] **Step 1: Write failing state and public-surface tests**

Add `test_c_api` to CMake and include only `<mslang/mslang.h>` plus the test framework and C standard headers. Initial cases must compile the public tags/config and exercise version, default/configured lifecycle, string evaluation, globals, and syntax/runtime result codes:

```c
MS_TEST(cApi, evalAndGlobals) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalStringAs(L, "answer := 40\nassert(answer == 40)\nfunc addTwo(v) {\n    return v + 2\n}\n", "globals.ms"));
  MS_ASSERT_TRUE(msGetGlobal(L, "answer") != NULL);
  MS_ASSERT_TRUE(msGetGlobal(L, "missing") == msNewNil(L));
  MsObject* value = msNewInt(L, 7);
  msRootPush(L, value);
  msSetGlobal(L, "answer", value);
  msRootPop(L);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(addTwo(answer) == 9)"));
  MsConfig config = {.gcThresholdBytes = 4096};
  MsState* configured = msNewStateWithConfig(&config);
  MS_ASSERT_TRUE(configured != NULL);
  msCloseState(configured);
  msCloseState(L);
}
```

Include checks for `MS_TYPE_NIL`, `MS_TYPE_STR`, `msVersionString()`, missing globals returning nil, null arguments, and `MS_ERROR_SYNTAX` from invalid source. Task 5 adds the explicit `msEvalFile` integration path through the committed embed fixture.

- [x] **Step 2: Verify the tests fail before implementation**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Expected: compilation fails because `mslang/mslang.h`, `MsConfig`, `msEvalStringAs`, or `msNewStateWithConfig` is absent. Record the first compiler error; do not treat a link-only workaround as a red API test.

- [x] **Step 3: Add the complete public header family and export macro**

Create guards named `MSLANG_INCLUDE_MSLANG_<HEADER>_H_`. Define `MS_API` in `version.h.in` using `MSLANG_BUILD_SHARED` and `mslang_EXPORTS`/`MSLANG_SHARED` on Windows, default visibility on other compilers, and empty static expansion. Set matching CMake compile definitions privately for the library and publicly for consumers.

Declare exactly the task 18 signatures. The public tag enum is:

```c
typedef enum {
  MS_TYPE_NIL,
  MS_TYPE_BOOL,
  MS_TYPE_INT,
  MS_TYPE_FLOAT,
  MS_TYPE_STR,
  MS_TYPE_LIST,
  MS_TYPE_DICT,
  MS_TYPE_FUNCTION,
  MS_TYPE_C_FUNCTION,
  MS_TYPE_CLASS,
  MS_TYPE_INSTANCE
} MsTypeTag;
```

Rename the internal enum type to `MsObjTag` without changing internal enumerator names or numeric values. Rename the internal inline helper as follows and update every internal caller:

```c
static inline size_t msStringByteLen(const struct MsString* s) {
  return s->byteLen;
}
```

Move `MsResult` solely to `state.h`; `error.h` includes `state.h`. Keep `msDelAttr` in `call.h`. Every declaration receives `MS_API` and an English function contract.

- [x] **Step 4: Extract one source-evaluation pipeline and implement state/global adapters**

Change `src/vm/ms_eval.c` to expose internally:

```c
MsResult msEvalSource(MsState* L, const char* source, size_t sourceLen, const char* chunkName);
```

Move the current lexer/parser/compiler/Proto/root/call logic from `msEvalFile` into it, replacing the fixed path with `chunkName`. Keep file reading in `msEvalFile`; call `msRaiseOSError(L, errno, "%s", path)` on open/seek/read failures and `msEvalSource` after a successful read. `msEvalStringAs` validates non-NULL source/chunkName and calls `msEvalSource(L, source, strlen(source), chunkName)`; `msEvalString` delegates with `<string>`.

Move `msNewState`, `msCloseState`, and `msVersionString` into `src/api/ms_state.c`. Add:

```c
MsState* msNewStateWithConfig(const MsConfig* config) {
  MsState* L = msNewState();
  if (L != NULL && config != NULL && config->gcThresholdBytes > 0) {
    L->gc.thresholdBytes = (size_t)config->gcThresholdBytes;
  }
  return L;
}
```

For globals, create and temporarily root the internal name, preserve an incoming value with a root when allocation can occur, call `msStateGetGlobal/msStateSetGlobal`, and restore the saved root depth on every path. Missing names return `msNewNil(L)`.

Add `src/api/ms_gc.c` now with NULL-checked delegates for `msRootPush`, `msRootPop`, `msGCDisable`, `msGCEnable`, and `msGCCollect`. This makes root discipline available to the state tests; Task 3 adds the deeper control/error assertions without changing these wrappers.

- [x] **Step 5: Build and run focused/regression tests**

Run:

```bash
cmake --build build
./build/test_c_api.exe
./build/test_string.exe
./build/test_compiler.exe
./build/test_vm.exe
```

Expected: all listed binaries exit 0. If implementation temporarily requires later API groups, add only their declarations in this task; do not add stub behavior to make tests green.

- [x] **Step 6: Commit the public surface and state pipeline**

```bash
git add CMakeLists.txt include/mslang src/api/ms_state.c src/api/ms_gc.c src/vm src/object tests/c
git commit -m "✨ feat(api): add public state and evaluation API"
```

### Task 2: Object construction, conversion, and containers

**Files:**
- Create: `src/api/ms_object.c`, `src/api/ms_container.c`
- Modify: `src/vm/ms_state.c`, `src/object/ms_list.c`, `src/object/ms_dict.c`, `tests/c/test_c_api.c`
- Test: `tests/c/test_c_api.c`, existing object/VM tests

- [x] **Step 1: Add failing construction, conversion, and container tests**

Create every scalar/container and assert tags and values. Include embedded NUL, negative list indices, missing dict keys, concatenation, truthiness, and type failures:

```c
MsObject* text = msNewStringN(L, "a\0b", 3);
MS_ASSERT_EQ(MS_TYPE_STR, msTypeOf(text));
MS_ASSERT_EQ(3, msStringLen(text));
MS_ASSERT_TRUE(!msAsBool(L, text) || msStringLen(text) == 3);
msRootPush(L, text);
MsObject* suffix = msNewString(L, "c");
msRootPush(L, suffix);
MsObject* joined = msStrConcat(L, text, suffix);
MS_ASSERT_EQ(4, msStringLen(joined));
msRootPop(L);
msRootPop(L);
```

Build a list `[1, 2]`, replace `-1` with `3`, append `4`, and assert all elements. Build a dict with a string key, test contains/get/delete, and assert a missing lookup returns nil without an error. Call `msListGet` on a non-list and `msAsCString` on an int; assert `NULL`, retrieve a non-NULL error with `msErrorGet`, and verify that the next `msErrorGet` returns NULL.

- [x] **Step 2: Verify the new cases are red**

Run `cmake --build build && ./build/test_c_api.exe`.

Expected: unresolved `msNewStringN`, `msTypeOf`, `msStrConcat`, or related symbols, or assertions fail for unimplemented conversions. Record the observed failure.

- [x] **Step 3: Implement object adapters**

Move nil/bool/int/float constructors and `msAsCString` out of `ms_state.c`. Implement `msNewString/N`, `msNewList`, `msNewDict`, `msTypeOf`, `msIsNil`, `msAsBool`, `msAsInt`, `msAsFloat`, and `msStringLen`. Map internal tags explicitly; state-taking APIs report unsupported input through the runtime error state, while pure `msTypeOf` returns the `MS_TYPE_NIL` sentinel for null and unsupported internal tags. `msAsInt` accepts int and truncates finite float values only when within `INT64_MIN..INT64_MAX`; `msAsFloat` accepts int/float. All other conversions set `TypeError` and return zero/NULL.

- [x] **Step 4: Implement container adapters and preserve operands**

Move existing list/dict public wrappers into `ms_container.c` and add string length to `msLen`. For concatenation, validate both tags, save `rootCount`, push both operands, call the existing `MS_OP_ADD` path, and restore roots on all exits:

```c
size_t rootCount = L->gc.rootCount;
if (msGcRootPush(L, a) != MS_OK || msGcRootPush(L, b) != MS_OK) {
  L->gc.rootCount = rootCount;
  return NULL;
}
struct MsObject* result = msObjectBinaryOp(L, MS_OP_ADD, a, b);
while (L->gc.rootCount > rootCount) {
  msGcRootPop(L);
}
return result;
```

Keep existing error messages and script-aligned negative indexing/missing-key behavior.

- [x] **Step 5: Run object/container and full C regression tests**

Run:

```bash
cmake --build build
./build/test_c_api.exe
ctest --test-dir build --output-on-failure
```

Expected: new tests and all pre-existing CTests pass; script count remains 142/142.

- [x] **Step 6: Commit object and container API**

```bash
git add src/api src/vm/ms_state.c src/object tests/c/test_c_api.c
git commit -m "✨ feat(api): add values and container operations"
```

### Task 3: Error objects and GC controls

**Files:**
- Create: `src/api/ms_error.c`
- Modify: `src/api/ms_gc.c`
- Modify: `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`, `src/gc/ms_gc.c`, `tests/c/test_c_api.c`, affected internal error users
- Test: `tests/c/test_c_api.c`, `tests/c/test_gc.c`

- [x] **Step 1: Add failing error and GC tests**

Cover all raise helpers and arbitrary error object identity:

```c
msRaiseTypeError(L, "bad %s", "value");
MS_ASSERT_TRUE(msErrorOccurred(L));
MsObject* error = msErrorGet(L);
MS_ASSERT_TRUE(error != NULL);
MS_ASSERT_TRUE(strstr(msAsCString(L, error), "TypeError: bad value") != NULL);
MS_ASSERT_TRUE(!msErrorOccurred(L));
msRootPush(L, error);
msRaise(L, error);
MS_ASSERT_TRUE(msErrorGet(L) == error);
msRootPop(L);
```

Also verify `msRaiseValueError`, `msRaiseRuntimeError`, `msRaiseOSError`, `msErrorClear`, nested disable/enable, manual collection while disabled, and a rooted long string surviving `msGCCollect`. Inspect `L->gc` only in the internal test translation unit to assert configured thresholds and collection counts; public consumers remain opaque.

- [x] **Step 2: Verify error/GC tests are red**

Run `cmake --build build && ./build/test_c_api.exe`.

Expected: missing `msErrorOccurred`, `msRaise`, `msRaiseOSError`, `msRootPush`, or `msGCCollect`, or failure of arbitrary-object identity. Record the failure.

- [x] **Step 3: Generalize the error slot and implement public errors**

Change `MsState.error` to `struct MsObject*`. `msStateErrorMessage` returns text only for string errors and NULL otherwise; `msStateSetError` continues creating string objects. GC marking already accepts the base object pointer. Move `msErrorGet` and existing public raise functions to `ms_error.c`, add query/clear/raise/OS functions, and leave `msRaiseAssertionError` as an internal declaration.

Use a shared `va_list` formatter. `msRaise` validates `L` and `excObj`, stores the exact object, and sets `MS_ERROR_RUNTIME`; `msRaiseOSError` formats `"OSError: <message>: <strerror(sysErrno)>"`. OOM continues to use a NULL error object plus `MS_ERROR_OOM`, so `msErrorOccurred` checks `errorResult != MS_OK`, not merely `error != NULL`.

- [x] **Step 4: Add GC public wrappers with validation**

Delegate after checking `L != NULL`:

```c
void msRootPush(MsState* L, MsObject* obj) {
  if (L != NULL) {
    (void)msGcRootPush(L, obj);
  }
}

void msGCCollect(MsState* L) {
  if (L != NULL) {
    (void)msGcCollect(L);
  }
}
```

Use exact delegates for pop/disable/enable. Do not add another root array or GC state. Empty-pop and enable-underflow retain internal debug assertions; public tests do not intentionally abort the process.

- [x] **Step 5: Run error/GC and allocation regression tests**

Run:

```bash
cmake --build build
./build/test_c_api.exe
./build/test_gc.exe
./build/test_vm.exe
```

Expected: all pass, including OOM error-state checks and zero live allocation blocks after close.

- [x] **Step 6: Commit error and GC API**

```bash
git add src/api src/vm src/gc tests/c/test_c_api.c tests/c/test_gc.c
git commit -m "✨ feat(api): expose errors and GC controls"
```

### Task 4: Callable objects, methods, and attributes

**Files:**
- Create: `src/api/ms_call.c`
- Modify: `src/vm/ms_vm.{h,c}`, `src/object/ms_class.c`, `tests/c/test_c_api.c`
- Test: `tests/c/test_c_api.c`, `tests/c/test_vm.c`

- [x] **Step 1: Add failing script/C call and attribute tests**

Evaluate fixtures defining `add(a, b)`, a class `Counter` with `__init__` and `increment`, and a C function registered as a global with `msNewCFunction` through the internal test include. Assert positional calls, zero arguments with `argv == NULL`, default arguments, C callback arguments, method calls, and attribute get/set/has/delete. Include forced GC inside the C callback to prove argv/callable rooting:

```c
static MsObject* testCallback(MsState* L, int64_t argc, MsObject** argv) {
  MS_ASSERT_EQ(1, argc);
  msGCCollect(L);
  return msNewInt(L, msAsInt(L, argv[0]) + 1);
}
```

Call a non-callable and read a missing attribute; each returns NULL with an error. `msHasAttr` for a missing name returns false without setting an error.

- [x] **Step 2: Verify call tests are red**

Run `cmake --build build && ./build/test_c_api.exe`.

Expected: unresolved `msCallObject/msCallMethod` or a failing callable/method assertion. Record the result before implementation.

- [x] **Step 3: Expose one internal VM callable entry**

Promote the existing `msVmCallValue` to a non-static internal declaration and extend it to handle `MS_TYPE_BOUND_METHOD` through `msVmCallBoundMethod`. Keep class instantiation behavior unchanged because task 18 permits only function and C-function handles:

```c
MsResult msVmCallObject(MsState* L, struct MsCoroutine* co, struct MsObject* callable,
    const struct MsCallArgs* args, struct MsObject** out);
```

Forward the existing static dispatcher to this function or rename it directly; use `struct MsCallArgs` with positional values and empty keyword arrays. Preserve frame/stack restoration on error.

- [x] **Step 4: Implement public calls and migrate attributes**

`msCallObject` rejects negative argc, argc greater than `INT_MAX`, and NULL argv with nonzero argc. `INT_MAX` itself passes public argument validation and fails safely later when resource limits or callable arity disallow it. Save root depth, root callable and every non-NULL argument, invoke `msVmCallObject`, and restore root depth on every exit. Return the result only when `MS_OK`; otherwise return NULL with the existing error.

`msCallMethod` obtains and roots the bound attribute, calls it with the original argv, and restores roots. Move `msGetAttr/msSetAttr/msHasAttr/msDelAttr` from `ms_class.c`; retain their internal C-string-to-string rooting. Adjust has-attr to clear only an ordinary missing-attribute error while preserving allocation/type failures.

- [x] **Step 5: Run call/attribute and complete Debug tests**

Run:

```bash
cmake --build build
./build/test_c_api.exe
./build/test_vm.exe
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: all CTests and all 142 existing scripts plus new API tests pass, with no root-depth leaks after success or error.

- [x] **Step 6: Commit callable and attribute API**

```bash
git add src/api/ms_call.c src/vm/ms_vm.* src/object/ms_class.c tests/c/test_c_api.c
git commit -m "✨ feat(api): call functions and access attributes"
```

### Task 5: Embedding example, script fixtures, and shared-library verification

**Files:**
- Replace: `examples/embed_demo.c`
- Create: `tests/fixtures/embed_fib.ms`, `tests/ms/c_api/fib.ms`, `fib.out`, `globals.ms`, `globals.out`
- Modify: `CMakeLists.txt`, `tests/c/test_c_api.c`
- Test: `embed-example`, `test_c_api`, script driver

- [x] **Step 1: Add the embed integration flow and fixtures before wiring tests**

The example accepts zero or one path. It must compare runtime/compile-time versions; evaluate fib/greeting source; root and call `fib(30)`; print the greeting; create/root `[1]`, publish it as `xs`, and evaluate `assert(xs[0] == 1)`; call greeting and print its TypeError; force GC and call `fib(10)`; close and print exactly:

```text
mslang 0.1.0
fib(30) = 832040
greeting
TypeError: 'str' object is not callable
fib(10) = 55
embed demo ok
```

Every failure prints `embed demo FAIL: <step>` to stderr and returns nonzero. Root `fib` before allocating arguments and root the list before `msSetGlobal`; do not use a result after a later unprotected allocation.

The file fixture defines recursive fib and `greeting := "greeting"`. `fib.ms` asserts `fib(30) == 832040` and `fib(10) == 55`, then prints `c api fib ok`. `globals.ms` defines a function using `global` to update a top-level counter, asserts the new value, and prints `c api globals ok`.

- [x] **Step 2: Register tests and verify they initially fail**

Add:

```cmake
add_test(NAME embed-demo COMMAND embed-example)
add_test(NAME embed-demo-file
    COMMAND embed-example "${PROJECT_SOURCE_DIR}/tests/fixtures/embed_fib.ms")
set_tests_properties(embed-demo embed-demo-file PROPERTIES
    PASS_REGULAR_EXPRESSION "embed demo ok")
```

Run `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build && ctest --test-dir build --output-on-failure`.

Expected: embed tests fail until the complete flow is correct; any compile or runtime failure identifies the API contract still needing implementation.

- [x] **Step 3: Complete the example and make both embed paths pass**

Implement small step-check helpers without hiding root pairing. Reuse the same function-call helper for fib(30) and fib(10), popping argument/function roots only after the call has consumed them. Print errors through `msErrorGet` and `msAsCString`, then close on failure. Run:

```bash
ctest --test-dir build -R 'embed-demo' --output-on-failure
python run_tests.py --filter 'c_api/*.ms'
```

Expected: both embed tests pass with the exact final line, and both script fixtures pass.

- [x] **Step 4: Verify static and shared consumers**

Run:

```bash
cmake --build build
./build/embed-example.exe
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared -R 'embed-demo|test_c_api' --output-on-failure
```

Expected: static and shared builds compile with `/W4 /WX`, link an external translation unit using only `<mslang/mslang.h>`, and all selected tests run successfully. No public declaration lacks `MS_API`.

- [x] **Step 5: Commit integration and export coverage**

```bash
git add CMakeLists.txt examples tests/fixtures tests/ms/c_api tests/c/test_c_api.c include/mslang
git commit -m "✅ test(api): add embedding and shared library coverage"
```

### Task 6: Completion records, review, and final verification

**Files:**
- Modify: `docs/tasks/18-c-api-foundation.md`, `docs/tasks/README.md`, this plan
- Test: complete Debug/Release/shared suites

- [x] **Step 1: Review public coverage and update completion records**

Compare every declaration in the eight public headers with exactly one exported implementation. Check the task acceptance list, including excluded `module.h`, `ctype.h`, and delayed constructors. Mark task 18 and the index complete only after local tests pass. Record actual test totals and explicitly leave Linux, macOS, and ASAN unverified. Do not weaken unrelated acceptance wording; annotate platform limitations beside the relevant item.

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

Expected: every build and test passes, artifact checking passes, and status contains only intended source/document changes.

- [x] **Step 3: Perform specification and code review**

Review the complete diff from `4134104`. Check public argument errors, `msErrorOccurred` under OOM, numeric conversion bounds, every root save/restore path, VM frame restoration, shared exports, and exact embed output. Fix in-scope findings with a failing regression test first, rerun affected suites, and commit fixes using the prescribed gitmoji format.

- [x] **Step 4: Commit completion records**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-21-task-18-c-api-foundation.md
git commit -m "📝 docs(api): complete task 18"
```

- [x] **Step 5: Controller integration follow-up**

The final whole-implementation review passed after adding direct-attribute GC regressions and required error-category prefixes. The branch was merged into `main` with `🔧 chore(api): merge task 18`. Post-merge Windows MSVC Debug verification passed 18/18 CTests and 144/144 scripts, followed by artifact and diff checks. The task branch and Worktree were removed.
