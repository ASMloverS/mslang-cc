# Task 20 Standard Library strings Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** Deliver all 21 `strings` functions, the C-backed Builder, and the overlapping built-in str methods with Unicode code-point semantics.

**Architecture:** Extend the existing pure-C string algorithm layer and generated Unicode tables. Keep module functions and str methods as thin wrappers, and add only the C custom-type infrastructure needed to construct, dispatch, represent, and finalize Builder instances.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-26-task-20-stdlib-strings-design.md`

**Worktree:** `.worktrees/task-20-stdlib-strings`; branch `task-20-stdlib-strings`.

**Baseline:** Windows MSVC Debug: 18/18 CTests and 170/170 scripts pass.

---

## File map

- Modify `src/object/ms_str_op.{c,h}`: shared Unicode case, search, split, replace, trim, repeat, and pad algorithms.
- Create `src/object/ms_case_table.c`, `tools/gen_unicode_tables.py`: checked-in Unicode simple-case/White_Space data and its offline generator.
- Create `stdlib/strings/ms_mod_strings.{c,h}`: argument validation, object boxing, module registration, and Builder callbacks.
- Modify `src/object/ms_string.{c,h}`, `src/object/ms_class.c`, `src/vm/ms_state_internal.h`, `src/gc/ms_gc.c`: built-in str method dispatch and cached GC roots.
- Create `include/mslang/ctype.h`, `src/object/ms_ctype.{c,h}`: public C type definitions and internal type/instance operations.
- Modify `include/mslang/mslang.h`, `src/object/ms_object.c`, `src/vm/{ms_builtin.c,ms_function.c,ms_vm.c}`, `src/api/ms_object.c`: C type representation, callability, traversal, size, finalization, and public type mapping.
- Modify `stdlib/ms_stdlib.c`, `CMakeLists.txt`: registration chain and source wiring.
- Create `tests/ms/stdlib/strings/`: positive, parity, error-category, Builder, and GC script fixtures.
- Modify `docs/tasks/20-stdlib-strings.md`, `docs/tasks/README.md`, and this plan: completion and actual verification records.

Run all commands from the Worktree root. Configure Debug in `build/`, Release in `build/release/`, and shared Debug in `build/shared/`. All compiler outputs must remain below `build/`.

### Task 1: Write the complete failing script acceptance suite

**Files:**
- Create: `tests/ms/stdlib/strings/case.ms`, `search.ms`, `split_join.ms`, `replace.ms`, `trim.ms`, `pad_repeat.ms`, `parity.ms`, `builder.ms`, `gc_pressure.ms`
- Create: `tests/ms/stdlib/strings/errors_type_*.ms`, `errors_value_*.ms` with `.exit` and `.err` companions

- [x] **Step 1: Add positive function fixtures**

Write real assertions with successful `print("<case> ok")` endings. Include these exact boundary assertions plus every example enumerated in the task document:

```ms
// case.ms
assert(strings.toUpper("héllo Grüße 中文") == "HÉLLO GRÜßE 中文")
assert(strings.toLower("HÉLLO World") == "héllo world")
assert(strings.title("héllo　wORLD  foo-bar") == "Héllo　World  Foo-bar")
print("case ok")
```

```ms
// search.ms
assert(strings.indexOf("héllo", "llo") == 2)
assert(strings.lastIndexOf("中文中", "中") == 2)
assert(strings.lastIndexOf("中文", "") == 2)
assert(strings.count("aaa", "aa") == 1)
assert(strings.count("中文", "") == 3)
assert(strings.contains("abc", ""))
assert(strings.hasPrefix("abc", ""))
assert(strings.hasSuffix("abc", ""))
print("search ok")
```

```ms
// split_join.ms
assert(strings.split("a中b中", "中") == ["a", "b", ""])
assert(strings.split("a中", "") == ["a", "中"])
assert(strings.splitN("a,b,c", ",", 2) == ["a", "b,c"])
assert(strings.splitN("a,b", ",", 0) == [])
assert(strings.splitN("a,b", ",", 1) == ["a,b"])
assert(strings.fields(" \t中　foo\nbar ") == ["中", "foo", "bar"])
assert(strings.fields(" \t\n") == [])
assert(strings.join(["a", "中", ""], "-") == "a-中-")
assert(strings.join([], ",") == "")
print("split join ok")
```

```ms
// replace.ms
assert(strings.replace("aaa", "aa", "b") == "ba")
assert(strings.replace("aaa", "a", "b", 2) == "bba")
assert(strings.replace("abc", "x", "y") == "abc")
assert(strings.replace("a中", "", "-") == "-a-中-")
assert(strings.replace("a中", "", "-", 2) == "-a-中")
assert(strings.replace("abc", "a", "x", 0) == "abc")
print("replace ok")
```

```ms
// trim.ms and pad_repeat.ms
assert(strings.trimSpace("　 hello\u00a0") == "hello")
assert(strings.trim("xy中hello中yx", "xy中") == "hello")
assert(strings.trim("abc", "") == "abc")
assert(strings.trimPrefix("foobar", "foo") == "bar")
assert(strings.trimSuffix("foobar", "bar") == "foo")
assert(strings.repeat("中", 3) == "中中中")
assert(strings.repeat("abc", 0) == "")
assert(strings.padLeft("中", 3, "界") == "界界中")
assert(strings.padRight("中", 3) == "中  ")
assert(strings.padLeft("abc", 2) == "abc")
print("trim ok")
print("pad repeat ok")
```

- [x] **Step 2: Add parity, Builder, and GC fixtures**

In `parity.ms`, compare all ten overlapping operations against their str receivers on ASCII, multibyte, and empty-boundary inputs:

```ms
text := "héllo　wORLD"
parts := ["héllo", "wORLD"]
assert(strings.toUpper(text) == text.toUpper())
assert(strings.toLower(text) == text.toLower())
assert(strings.split(text, "　") == text.split("　"))
assert(strings.join(parts, "·") == "·".join(parts))
assert(strings.contains(text, "llo") == text.contains("llo"))
assert(strings.hasPrefix(text, "hé") == text.hasPrefix("hé"))
assert(strings.hasSuffix(text, "RLD") == text.hasSuffix("RLD"))
assert(strings.replace(text, "l", "L") == text.replace("l", "L"))
assert(strings.trimSpace(" 中　") == " 中　".trimSpace())
assert(strings.indexOf(text, "wORLD") == text.indexOf("wORLD"))
assert("abc".len() == 3)
print("parity ok")
```

In `builder.ms`, assert empty output, chained identity using `is`, non-clearing `toString`, `str(builder)`, and 2000 writes compared with `strings.repeat("ab", 2000)`. In `gc_pressure.ms`, perform 2000 iterations of mixed case/split/join/replace operations and Builder writes, then verify module and Builder remain alive.

- [x] **Step 3: Add negative fixtures before wrappers**

Create one script per first failing call, each with `.exit` containing `1` and `.err` containing the required category. Cover non-str receiver argument, wrong arity, non-int `splitN`/`replace`/`repeat`/pad width, non-list `join`, non-str list element, non-str search/separator/pad/cutset arguments, `strings.repeat("x", -1)`, empty and multi-rune pads, non-str Builder write, and Builder method arity. Use `TypeError:` for the first group and `ValueError:` for negative repeat and invalid pad.

- [x] **Step 4: Verify the suite is red for the missing public behavior**

Run:

```bash
python run_tests.py --filter "stdlib/strings/*.ms"
```

Expected: every positive script exits 1 because global `strings` is undefined; negative fixtures fail their `.err` checks until the real categorized errors exist. Record the first diagnostic. Do not add a placeholder global.

- [x] **Step 5: Commit the failing acceptance fixtures**

```bash
git add tests/ms/stdlib/strings
git commit -m "✅ test(strings): add task 20 acceptance fixtures"
```

### Task 2: Generate Unicode data and implement case mapping

**Files:**
- Create: `tools/gen_unicode_tables.py`, `src/object/ms_case_table.c`
- Create: `stdlib/strings/ms_mod_strings.{c,h}`
- Modify: `src/object/ms_str_op.{c,h}`, `stdlib/ms_stdlib.c`, `CMakeLists.txt`
- Test: `tests/ms/stdlib/strings/case.ms` and case-related type errors

- [x] **Step 1: Implement the offline generator and generated table**

Write fully typed PEP 8 Python with `main(argv: list[str] | None = None) -> int`. Accept `--input`, `--output`, and `--version`; parse UnicodeData semicolon fields 12/13 only when they contain exactly one code point, and reject malformed rows. Emit records `{first, last, delta, alternating}` for upper/lower mappings and a sorted White_Space array. Coalesce only mappings with identical deltas and contiguous source/target runes; encode one-code-point alternating pairs separately. Include the exact generator command and version in the C header comment.

Download the official Unicode 16.0.0 `UnicodeData.txt` into `build/unicode/UnicodeData.txt`, run the generator from the Worktree root to `src/object/ms_case_table.c`, then run it again to `build/unicode/ms_case_table.c` and compare the files byte-for-byte.

- [x] **Step 2: Declare and implement case algorithms**

Add these exact public internal declarations:

```c
uint32_t msUnicodeToUpperRune(uint32_t rune);
uint32_t msUnicodeToLowerRune(uint32_t rune);
bool msUnicodeIsSpace(uint32_t rune);
MsResult msStrOpToUpper(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpToLower(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpTitle(const char* s, size_t len, struct MsStrBuf* out);
```

Include `<stdbool.h>` in the self-contained header. Use ASCII fast paths, binary-search generated records, decode/map/encode one rune at a time, and make `title` toggle only on White_Space. Propagate buffer OOM without modifying script objects.

- [x] **Step 3: Add registration and case wrappers**

Implement `mslangInit_strings` and `msStringsRegister` following `msFmtRegister`, initially registering `toUpper`, `toLower`, and `title`. Each wrapper requires exactly one str, calls the algorithm, boxes the bytes, frees its buffer on every path, and maps allocation failure through `msStateSetOom`. Wire `msStdlibRegisterAll` to run fmt then strings, and add the new C sources to both static/shared source lists through `MSLANG_SOURCES`.

- [x] **Step 4: Run case and regression tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/strings/case*.ms"
python run_tests.py --filter "stdlib/strings/errors_type_*.ms"
ctest --test-dir build --output-on-failure
```

Expected: `case.ms` and its applicable error fixtures pass; unrelated positive strings fixtures remain red because their functions are not yet registered; all existing CTests pass.

- [x] **Step 5: Commit Unicode case support**

```bash
git add CMakeLists.txt tools/gen_unicode_tables.py src/object/ms_case_table.c src/object/ms_str_op.* stdlib tests/ms/stdlib/strings
git commit -m "✨ feat(strings): add Unicode case mapping"
```

### Task 3: Implement search, split, fields, and join

**Files:**
- Modify: `src/object/ms_str_op.{c,h}`, `stdlib/strings/ms_mod_strings.c`
- Test: `tests/ms/stdlib/strings/search.ms`, `split_join.ms`, associated negative fixtures

- [x] **Step 1: Add search and split algorithm interfaces**

Declare and implement the exact task interfaces:

```c
int64_t msStrOpIndex(const char* s, size_t sLen, const char* sub, size_t subLen);
int64_t msStrOpLastIndex(const char* s, size_t sLen, const char* sub, size_t subLen);
size_t msStrOpCount(const char* s, size_t sLen, const char* sub, size_t subLen);
MsResult msStrOpSplit(const char* s, size_t sLen, const char* sep, size_t sepLen,
    int64_t maxPieces, struct MsStrSlice** out, size_t* outCount);
MsResult msStrOpFields(const char* s, size_t sLen, struct MsStrSlice** out, size_t* outCount);
```

Use bounded `memcmp` search, non-overlapping advancement, empty-sub rune-boundary rules, and two-pass slice allocation. Set outputs to `NULL`/`0` before work, check all size arithmetic, and leave ownership with the caller.

- [x] **Step 2: Add search wrappers**

Register `contains`, `hasPrefix`, `hasSuffix`, `indexOf`, `lastIndexOf`, and `count`. Require exact argc and str arguments. Return bool/int objects; convert byte offsets to rune indices only on matches, with empty `lastIndexOf` returning the full rune count.

- [x] **Step 3: Add split, fields, and join wrappers**

Register `split`, `splitN`, `fields`, and `join`. Save root depth, create and root each result list before boxing slices, append through `msListAppendValue`, restore roots on every exit, and free slices after boxing. `join` validates the complete list before reading element pointers, then appends separator and element bytes to one `MsStrBuf` with overflow-safe algorithms.

- [x] **Step 4: Run focused and regression tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/strings/search.ms"
python run_tests.py --filter "stdlib/strings/split_join.ms"
python run_tests.py --filter "stdlib/strings/errors_*.ms"
ctest --test-dir build --output-on-failure
```

Expected: both positive fixtures and all applicable errors pass with no invalid frees or root-depth failures.

- [x] **Step 5: Commit search and collection operations**

```bash
git add src/object/ms_str_op.* stdlib/strings tests/ms/stdlib/strings
git commit -m "✨ feat(strings): add search split and join"
```

### Task 4: Implement replace, trim, repeat, and padding

**Files:**
- Modify: `src/object/ms_str_op.{c,h}`, `stdlib/strings/ms_mod_strings.c`
- Test: `tests/ms/stdlib/strings/{replace,trim,pad_repeat}.ms` and value/type errors

- [x] **Step 1: Implement remaining algorithms**

Add the exact declarations from the approved task document for `msStrOpReplace`, `msStrOpTrimSpace`, `msStrOpTrimCutset`, `msStrOpRepeat`, `msStrOpPadLeft`, and `msStrOpPadRight`. Use `msStrOpIndex` for non-overlapping replacement, decode backward by scanning forward to remember the previous rune boundary for right trims, interpret cutset as runes, and check repetition/padding arithmetic before appending. Negative repeat is rejected by the wrapper; algorithm repeat accepts only non-negative counts.

- [x] **Step 2: Implement wrappers and validation**

Register `replace` with three or four arguments defaulting to `-1`, both trims/prefix/suffix, `repeat`, and two- or three-argument pads defaulting to ASCII space. Require int counts/widths and str text arguments. Reject negative repeat and pads whose UTF-8 decoding does not consume exactly one rune with ValueError. Box trimmed views directly and free all growable outputs after boxing.

- [x] **Step 3: Run focused and full current strings tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/strings/replace.ms"
python run_tests.py --filter "stdlib/strings/trim.ms"
python run_tests.py --filter "stdlib/strings/pad_repeat.ms"
python run_tests.py --filter "stdlib/strings/*.ms"
```

Expected: all function fixtures and errors pass; parity and Builder remain red only for their missing behavior.

- [x] **Step 4: Commit remaining module functions**

```bash
git add src/object/ms_str_op.* stdlib/strings tests/ms/stdlib/strings
git commit -m "✨ feat(strings): add replace trim repeat and pad"
```

### Task 5: Add built-in str methods through the same algorithms

**Files:**
- Modify: `src/object/ms_string.{c,h}`, `src/object/ms_class.c`, `src/vm/ms_state_internal.h`, `src/gc/ms_gc.c`
- Test: `tests/ms/stdlib/strings/parity.ms` and existing scripts

- [x] **Step 1: Verify parity fails specifically at missing str methods**

Run `python run_tests.py --filter "stdlib/strings/parity.ms"`.

Expected: runtime AttributeError for `str.toUpper`; module function assertions themselves are already green.

- [x] **Step 2: Implement str method dispatch and wrappers**

Add `struct MsObject* stringMethods[11]` to `MsState` and mark those entries in `msGcMarkRoots`. Implement `msStringMethod(L, name, create)` using the list-method caching pattern, and add the string branch to `msClassContainerMethod`. Implement `len`, `toUpper`, `toLower`, `split`, `join`, `contains`, `hasPrefix`, `hasSuffix`, `replace`, `trimSpace`, and `indexOf`; receiver is `argv[0]`, visible arity excludes it, and `replace` always uses unlimited replacement. Do not register module-only names or `format`.

- [x] **Step 3: Run parity and complete regressions**

```bash
cmake --build build
python run_tests.py --filter "stdlib/strings/parity.ms"
python run_tests.py
ctest --test-dir build --output-on-failure
```

Expected: parity passes and all pre-existing scripts/CTests remain green.

- [x] **Step 4: Commit built-in str parity**

```bash
git add src/object/ms_string.* src/object/ms_class.c src/vm/ms_state_internal.h src/gc/ms_gc.c tests/ms/stdlib/strings
git commit -m "✨ feat(string): share methods with strings module"
```

### Task 6: Add minimal C custom types and Builder

**Files:**
- Create: `include/mslang/ctype.h`, `src/object/ms_ctype.{c,h}`
- Modify: `include/mslang/mslang.h`, `src/api/ms_object.c`, `src/object/{ms_class.c,ms_object.c}`, `src/vm/{ms_builtin.c,ms_function.c,ms_state_internal.h,ms_vm.c}`, `src/gc/ms_gc.c`, `stdlib/strings/ms_mod_strings.c`, `CMakeLists.txt`
- Test: `tests/ms/stdlib/strings/{builder,gc_pressure}.ms`, Builder errors, embed CTests

- [x] **Step 1: Verify Builder tests fail before C type implementation**

Run:

```bash
python run_tests.py --filter "stdlib/strings/builder.ms"
python run_tests.py --filter "stdlib/strings/gc_pressure.ms"
```

Expected: missing `strings.builder` attribute, not a crash or placeholder object.

- [x] **Step 2: Implement public and internal C type objects**

Define the exact public `MsTypeDef`, `msDefineType`, and `msCInstanceData` declarations in a self-contained `ctype.h` included by `mslang.h`. Implement:

```c
struct MsCType {
  struct MsObjectHeader header;
  struct MsString* name;
  size_t instanceSize;
  MsCFunction init;
  void (*finalize)(struct MsObject* obj);
  struct MsObject* (*toString)(MsState* L, struct MsObject* obj);
  struct MsDict* methods;
};

struct MsCInstance {
  struct MsObjectHeader header;
};

struct MsObject* msNewCInstance(MsState* L, struct MsCType* type);
struct MsObject* msCTypeMethod(struct MsCType* type, const struct MsString* name);
```

Use tag `MS_TYPE_CLASS` for the type object and `MS_TYPE_C_TYPE` for instances, replace an instance's `header.type` with `(struct MsType*)type`, inline and zero the data area, and check `sizeof + instanceSize` overflow. Add a state-rooted list of defined C types; root type, name, methods, and list across construction. Traverse type names/method dictionaries, account exact instance sizes, call finalize before freeing instance storage, and map C instances to public `MS_TYPE_INSTANCE` while C type objects map to `MS_TYPE_CLASS`.

- [x] **Step 3: Wire attributes, calls, and representation**

For C instances, look up C methods and return bound methods; reject attribute writes/deletes. Distinguish C type objects from user classes through the state-rooted C type registry before any `MsClass` cast. Add C type call support in both `msVmCallObject` and the bytecode call path by sharing an instantiation helper: allocate and root the instance, prepend it to init arguments, reject arguments when init is NULL, and return the instance after successful init. Route `str`/`print` through `toString`, with `<Name object>` fallback.

- [x] **Step 4: Implement Builder and registration**

Define `struct MsStrBuilder { struct MsStrBuf buf; }`. Register a `StringBuilder` type with `write`/`toString` methods, finalize, and representation callback. `strings.builder()` requires zero arguments, constructs through `msNewCInstance`, and initializes the buffer. `write` appends one str and returns `argv[0]`; `toString` boxes without clearing. Register `builder` only after the type has been rooted successfully.

- [x] **Step 5: Run Builder, GC, embedding, and full Debug tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/strings/builder.ms"
python run_tests.py --filter "stdlib/strings/gc_pressure.ms"
python run_tests.py
ctest --test-dir build --output-on-failure
```

Expected: all strings fixtures, embed tests, existing scripts, and CTests pass, including automatic and shutdown finalization without leaks.

- [x] **Step 6: Commit C type and Builder support**

```bash
git add CMakeLists.txt include/mslang src/api src/object src/vm src/gc stdlib/strings tests/ms/stdlib/strings
git commit -m "✨ feat(strings): add C-backed string builder"
```

### Task 7: Completion records, review, and final verification

**Files:**
- Modify: `docs/tasks/20-stdlib-strings.md`, `docs/tasks/README.md`, this plan
- Test: complete Debug, Release, and shared suites

- [x] **Step 1: Audit acceptance coverage and update records**

Compare every task 20 acceptance item with source and fixtures. Confirm all 22 names, exact include guards, self-contained headers, generated-table reproducibility, code-point semantics, ten shared operations, C type rooting/finalization, negative categories, and no module-only str methods. Mark the task and index complete only after local tests pass. Record actual totals and explicitly leave Linux, macOS, and ASAN unverified.

- [x] **Step 2: Run final Debug, Release, shared, and hygiene checks**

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

Review the complete diff from `62d8f75`. Check Unicode range generation, every empty-input boundary, signed count/width handling, allocation overflow, list/root restoration, C instance type pointers, init/method binding, representation callbacks, finalization during sweep and shutdown, and shared exports. Fix each in-scope defect with a failing regression first, rerun affected suites, and commit fixes using the prescribed gitmoji format.

- [x] **Step 4: Commit completion records**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-26-task-20-stdlib-strings.md
git commit -m "📝 docs(strings): complete task 20"
```

- [x] **Step 5: Merge and clean up after verification**

From the main Worktree, confirm it is clean, merge `task-20-stdlib-strings` with a non-fast-forward merge commit named `🔧 chore(strings): merge task 20`, rerun Debug CTests/scripts and hygiene checks on `main`, then remove the task Worktree and delete the local branch. Do not push to a remote or delete any unrelated branch.

## Actual implementation and verification notes

- Tasks 1–6 were completed in the isolated Worktree using red-green TDD. The initial suite failed 29/29 for the expected missing behavior. Three fixture expectations were corrected where the fixtures themselves contradicted the approved title/replacement semantics.
- The complete diff was independently reviewed. Four findings were fixed with regressions in `567be4b`: eager StringBuilder registration prevents public type confusion, `splitN("", "", 1)` returns `[""]`, C payload offsets preserve `max_align_t` alignment, and direct C API tests cover both constructor entry points, initialization errors, alignment, explicit GC, and shutdown finalization. Independent re-review found no remaining Critical or Important issues.
- Unicode generation is deterministic. Independent review compared all 1,477 uppercase and 1,460 lowercase mappings against official Unicode 16.0.0 data and confirmed the 25 White_Space entries.
- Final Windows x64 MSVC 14.38.33130 results: static Debug (`/RTC1`), static Release, and shared Debug each configured and built successfully, with **18/18 CTests** and **199/199 scripts** in every configuration. The focused strings suite passed **29/29**.
- Four changed/new headers passed standalone MSVC `/W4 /WX` compilation probes. Generated tables matched byte-for-byte, `python tools/check_build_artifacts.py .` found no artifacts outside `build/`, and `git diff --check` passed.
- Linux, macOS, and ASAN were not verified on this machine. Individual wrappers do not all have OOM fault-injection coverage; this is a residual test limitation, not a claimed verification result.
- The branch was merged into `main` with `🔧 chore(strings): merge task 20`. Post-merge Windows MSVC Debug verification passed **18/18 CTests** and **199/199 scripts**, followed by successful artifact and diff checks. The task branch and Worktree were removed after verification.
