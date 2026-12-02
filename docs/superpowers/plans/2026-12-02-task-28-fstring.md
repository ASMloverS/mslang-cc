# Task 28 F-string Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Compile and execute mslang f-strings with static and dynamically nested Python-style format specifications while sharing the existing fmt rendering engine.

**Architecture:** Add a focused compiler module that emits text constants, ordinary expression bytecode, format operations, and one-shot string joins. Add a pure Python-spec frontend beside the existing Go frontend, then implement two VM opcodes without changing lexer tokens or AST shapes.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-12-02-task-28-fstring-design.md` and `docs/tasks/28-fstring.md`.

**Worktree:** `.worktrees/task-28-fstring`; branch `task-28-fstring`.

**Starting point:** `231444c`; the untouched `e8412ad` baseline passed 20/20 CTests and 347/347 scripts.

**Execution record:** Implemented through `7a90da4` (Python spec and opcodes), `b66ccac` (VM), `92a8c63` (static compilation), `d43a3f2` (nested fields), `567a1b4` (bracket-aware nested expressions), `7f95924` (review hardening), and `d54932e` (quote-fill boundary).

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 21/21 CTests and 369/369 scripts. Five changed headers pass standalone `/W4 /WX` probes; artifact, whitespace, and line-width checks pass. Linux, macOS, and ASAN remain unverified.

**Review:** Independent complete-diff review found scanner, empty-join, zero-count stack, diagnostic-location, and Python zero-padding issues. Each received a red regression and a fix in `7f95924`; the follow-up quote-fill boundary was fixed in `d54932e`. Final re-review reported no remaining Critical or Important issues and marked the result ready to merge.

**Merge:** Merge commit `73b36d2` is on `main`; merged `main` passes 21/21 Debug CTests and 369/369 scripts. The task worktree and development branch were deleted.

---

## File map

- Create `src/compiler/ms_fstring.{c,h}`: f-string bytecode emission and nested-format expression parsing.
- Modify `src/compiler/ms_compiler.{c,h}`: expose the minimal internal expression/emission/diagnostic entries and dispatch `MS_AST_FSTRING`.
- Modify `src/object/ms_format.{c,h}`: add `msFormatParsePySpec` and fix only test-proven shared-engine gaps.
- Modify `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`: add and execute `FORMAT_VALUE` and `BUILD_STRING`.
- Modify `CMakeLists.txt`: compile the new compiler module and optional focused format C test.
- Modify `tests/c/test_opcode.c`, `test_compiler.c`, `test_vm.c`; create `tests/c/test_format.c`: pin metadata, bytecode, parsing, execution, and errors.
- Create `tests/ms/fstring/`: all positive and negative acceptance fixtures from the task contract.
- Modify `docs/tasks/28-fstring.md`, `docs/tasks/README.md`, the design, and this plan with actual adaptations and verification evidence.

Run commands from the worktree root unless a header probe explicitly requires `build/` as its working directory. Keep generated files below `build/`.

### Task 1: Acceptance fixtures and red baseline

**Files:**
- Create: `tests/ms/fstring/*.ms`, required `.exit` and `.err` companions
- Modify: this plan

- [x] **Step 1: Add basic, escape, format, nested, and parity scripts**

Create `basic.ms`, `escape.ms`, `format.ms`, `nested.ms`, and `parity.ms`. Every positive script ends with a distinctive `print("<name> ok")`. Include these exact assertions plus every case listed in `docs/tasks/28-fstring.md`:

```ms
assert(f"" == "")
value := 41
assert(f"x = {value + 1:08d}" == "x = 00000042")
assert(f"{value}" == str(value))
assert(f"{{{value}}}" == "{41}")
assert(f"{7:中>3}" == "中中7")
assert(f"{-42:08d}" == "-0000042")
assert(f"{255:#x}" == "0xff")
assert(f"{0.125:%}" == "12.500000%")
width := 8
precision := 2
assert(f"{value:{width}d}" == "00000041")
assert(f"{3.14159:.{precision}f}" == "3.14")
assert(f"{255:x}" == fmt.sprintf("%x", 255))
assert(f"{3.14159:.2f}" == fmt.sprintf("%.2f", 3.14159))
```

Add the full type-to-default-str matrix, arbitrary expression forms, Unicode precision/width, nested f-strings, nested fields with their own specs, local shadowing, literal-brace fill, and instance `__str__`/fallback `__repr__` cases.

- [x] **Step 2: Add static, runtime, and nested-syntax negative scripts**

Split first-failure cases into separate `errors_spec_*.ms` and `errors_nest_*.ms` files. Give each exiting script a `.exit` containing `1`; add `.err` companions where the suite should pin E320, E321, E322, or ValueError text. Add a non-exiting `errors_caught.ms` that catches ValueError and checks its message. Cover `zz`, `.`, width overflow, `,`/`_`/`n`/`c`, wrong type/verb pairs, non-numeric `=`, invalid dynamic specs, unmatched braces, and invalid nested expressions.

- [x] **Step 3: Run new scripts and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "fstring/*.ms"
```

Expected: every positive script fails at compilation because `MS_AST_FSTRING` is not implemented; each negative case must fail for the documented reason once support exists, not be weakened to match an incidental parser error.

- [x] **Step 4: Commit acceptance fixtures and plan**

```bash
git add docs/superpowers/plans/2026-12-02-task-28-fstring.md docs/superpowers/specs/2026-12-02-task-28-fstring-design.md tests/ms/fstring
git commit -m "✅ test(fstring): add task 28 acceptance fixtures"
```

### Task 2: Python format parser and opcode metadata

**Files:**
- Create: `tests/c/test_format.c`
- Modify: `tests/c/test_opcode.c`, `src/object/ms_format.{c,h}`, `src/vm/ms_opcode.{c,h}`, `CMakeLists.txt`

- [x] **Step 1: Write failing parser and metadata tests**

Add `mslang_add_c_test(test_format)` and table-driven tests that call:

```c
struct MsFormatSpec spec;
size_t errAt = 0;
MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("中>+#08.2f", 10, &spec, &errAt));
MS_ASSERT_EQ((uint32_t)0x4e2d, spec.fill);
MS_ASSERT_EQ('>', spec.align);
MS_ASSERT_EQ('+', spec.sign);
MS_ASSERT_TRUE(spec.alternate);
MS_ASSERT_TRUE(spec.zeroPad);
MS_ASSERT_EQ(8, spec.width);
MS_ASSERT_EQ(2, spec.precision);
MS_ASSERT_EQ('f', spec.type);
```

Also cover empty input, align without fill, every sign/type, zero width, string precision, invalid trailing bytes, missing precision, overflow, rejected grouping/types, and invalid UTF-8. In `test_opcode.c`, require `MS_OP_COUNT == 79`, include both new opcodes in the v0.2 exclusion list, update 16 exclusions and 63 v0.1 opcodes, and assert both names and `MS_OPFMT_ABC`.

- [x] **Step 2: Run focused tests red**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Expected: compilation fails because `msFormatParsePySpec`, `MS_OP_FORMAT_VALUE`, and `MS_OP_BUILD_STRING` are absent.

- [x] **Step 3: Implement the pure parser and append metadata**

Declare the self-contained API:

```c
MsResult msFormatParsePySpec(const char* spec, size_t specLen,
    struct MsFormatSpec* out, size_t* errAt);
```

Initialize `out` with `msFormatSpecInit`. Decode at most one fill rune with `msUtf8DecodeRune`; consume align, sign, `#`, `0`, width, precision, and one type in that order. Use a decimal helper that rejects values above `INT32_MAX`. Set `*errAt` to the offending byte and return `MS_ERROR_SYNTAX` without allocating or touching `MsState`.

Append after `MS_OP_SET_ADD`:

```c
MS_OP_FORMAT_VALUE, MS_OP_BUILD_STRING,
```

Add matching `opInfoTable` entries:

```c
[MS_OP_FORMAT_VALUE] = { "MS_OP_FORMAT_VALUE", MS_OPFMT_ABC },
[MS_OP_BUILD_STRING] = { "MS_OP_BUILD_STRING", MS_OPFMT_ABC },
```

- [x] **Step 4: Run focused and fmt regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(format|opcode|string|object)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "stdlib/fmt/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "stdlib/strings/*.ms"
```

Expected: all focused tests and existing fmt/strings scripts pass.

- [x] **Step 5: Commit parser and opcode support**

```bash
git add CMakeLists.txt src/object/ms_format.c src/object/ms_format.h src/vm/ms_opcode.c src/vm/ms_opcode.h tests/c/test_format.c tests/c/test_opcode.c
git commit -m "✨ feat(format): parse Python format specifications"
```

### Task 3: VM formatting and string joining

**Files:**
- Modify: `src/vm/ms_vm.c`
- Test: `tests/c/test_vm.c`

- [x] **Step 1: Add failing hand-built-proto VM tests**

Follow `buildListCreatesList` and `buildContainersRecoverAfterUnderflow`. Emit constants and `FORMAT_VALUE` for nil/default, static `"08d"`, invalid `"zz"`, and invalid type/verb combinations; assert returned string bytes or `MS_ERROR_RUNTIME` plus ValueError state. Emit three strings and `MS_OP_BUILD_STRING` with Bx 3, assert exact UTF-8 concatenation, then cover Bx 0, underflow, allocation failure, and GC pressure. Register every test in `msTestCases`.

- [x] **Step 2: Run VM tests red**

```bash
cmake --build build
ctest --test-dir build -R test_vm --output-on-failure
```

Expected: the new tests fail at the unimplemented opcode default branch.

- [x] **Step 3: Implement `FORMAT_VALUE`**

In the dispatch loop, require two stack slots and nil/str spec. Initialize a default spec or parse the spec bytes; on parse failure call:

```c
msRaiseValueError(L, "invalid format specification at byte %zu", errAt);
```

Render through `msStrBuf` and `msFormatValue`, create the result with `msNewStringN`, and keep inputs on the evaluation stack until success. Refresh `frame` after any call that can allocate or execute `__str__`; restore root depth and free the buffer on every exit. On success replace the two inputs with one result.

- [x] **Step 4: Implement `BUILD_STRING`**

Require Bx available strings; Bx 0 produces an empty string. Sum `msStringByteLen` with `SIZE_MAX` overflow checks, allocate once with `msNewStringN` semantics, copy segments in stack order, and only then reduce `stackTop` by Bx and push the result. Return the existing runtime-error path for malformed internal stacks and the OOM path for failed allocation.

- [x] **Step 5: Run focused and exception regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(vm|format|opcode)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "exceptions/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "stdlib/fmt/*.ms"
```

Expected: all executed tests pass; f-string scripts remain red until compiler dispatch exists.

- [x] **Step 6: Commit VM support**

```bash
git add src/vm/ms_vm.c tests/c/test_vm.c
git commit -m "✨ feat(vm): execute f-string format and join opcodes"
```

### Task 4: Static f-string compilation

**Files:**
- Create: `src/compiler/ms_fstring.{c,h}`
- Modify: `src/compiler/ms_compiler.{c,h}`, `CMakeLists.txt`
- Test: `tests/c/test_compiler.c`, `tests/ms/fstring/{basic,escape,format,parity}.ms`

- [x] **Step 1: Add failing compiler bytecode and diagnostic tests**

Compile `values := f"a{x:08d}b"` and assert the ordered subsequence:

```c
MS_OP_LOAD_CONST, MS_OP_LOAD_GLOBAL, MS_OP_LOAD_CONST,
MS_OP_FORMAT_VALUE, MS_OP_LOAD_CONST, MS_OP_BUILD_STRING
```

Check Bx 3 and stackSize. Compile empty and text-only f-strings and assert no `FORMAT_VALUE` or `BUILD_STRING`. Compile `f"{x:zz}"` and assert `MS_ERROR_SYNTAX`, E320, and the adjusted source column.

- [x] **Step 2: Run compiler tests red**

```bash
cmake --build build
ctest --test-dir build -R test_compiler --output-on-failure
```

Expected: the current generic E307 path rejects all three positive compilations.

- [x] **Step 3: Add compiler integration and text/static-spec emission**

Declare the public internal entry with the required guard:

```c
MsResult msFstringCompile(struct MsCompiler* c, const struct MsAst* node);
```

Expose only the existing expression compiler, ABC emitter, constant-object emitter, source-node setter, and diagnostic helpers needed by the new module. Add `src/compiler/ms_fstring.c` to `MSLANG_SOURCES` and dispatch `MS_AST_FSTRING` in `msCompilerCompileExpr`.

For TEXT, call `msLexerUnescapeFstringText`, create `msStringNew`, free the decoded buffer, and emit the constant. For EXPR, compile the expression; emit nil or the validated static format string; emit `FORMAT_VALUE` with stack delta -1. Finish with `BUILD_STRING` and delta `1 - partCount`, or skip it for zero/one segment. Reject counts above `UINT16_MAX` before casting.

- [x] **Step 4: Run static f-string scripts and regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm|format|opcode)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "fstring/basic.ms"
python run_tests.py --mslang build/mslang.exe --filter "fstring/escape.ms"
python run_tests.py --mslang build/mslang.exe --filter "fstring/format.ms"
python run_tests.py --mslang build/mslang.exe --filter "fstring/parity.ms"
```

Expected: static positive and relevant error scripts pass; nested-only cases remain red.

- [x] **Step 5: Commit static compilation**

```bash
git add CMakeLists.txt src/compiler/ms_compiler.c src/compiler/ms_compiler.h src/compiler/ms_fstring.c src/compiler/ms_fstring.h tests/c/test_compiler.c
git commit -m "✨ feat(compiler): compile static f-strings"
```

### Task 5: Nested replacement fields and nested f-strings

**Files:**
- Modify: `src/compiler/ms_fstring.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/fstring/nested.ms`, `errors_*.ms`

- [x] **Step 1: Add failing nested compiler tests**

Compile `values := f"{value:{width}d}"` and assert nested expression bytecode is emitted into the same proto before two `FORMAT_VALUE` operations and the inner/outer joins. Add E321 unmatched-brace and E322 invalid-expression cases; assert diagnostic line/column points into the original source rather than a synthetic buffer.

- [x] **Step 2: Run nested tests red**

```bash
cmake --build build
ctest --test-dir build -R test_compiler --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "fstring/nested.ms"
```

Expected: dynamic specs are rejected or produce incorrect bytecode before nested expansion is implemented.

- [x] **Step 3: Implement recursive format-slice emission**

Write a scanner that tracks brace depth, recognizes doubled braces, emits literal pieces as constants, and records single-field slices. Split each field at its first depth-zero colon. Parse the expression by initializing a child lexer/arena/parser over the slice, setting the child lexer starting line/column, calling `msParserParse`, and requiring:

```c
root != NULL && root->kind == MS_AST_SOURCE_FILE
    && root->as.block.count == 1
    && root->as.block.items[0]->kind == MS_AST_EXPR_STMT
```

Compile `root->as.block.items[0]->as.exprStmt.expr` into the current compiler, recursively emit any child spec, and destroy the child arena/lexer after use. Emit nil for a missing child spec and `FORMAT_VALUE` for the nested field. Join the resolved spec with `BUILD_STRING`, then let the outer interpolation emit its own `FORMAT_VALUE`. Report E321/E322 and preserve OOM as the sticky result.

- [x] **Step 4: Run all f-string tests and full Debug regression**

```bash
cmake --build build
python run_tests.py --mslang build/mslang.exe --filter "fstring/*.ms"
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: all f-string fixtures, all CTests, and the complete script suite pass.

- [x] **Step 5: Commit nested support**

```bash
git add src/compiler/ms_fstring.c tests/c/test_compiler.c tests/ms/fstring
git commit -m "✨ feat(compiler): compile nested f-string format fields"
```

### Task 6: Review, cross-configuration verification, and merge

**Files:**
- Modify: `docs/tasks/28-fstring.md`, `docs/tasks/README.md`, design, plan, and any code with review findings

- [x] **Step 1: Review the complete diff**

```bash
git diff --check main...HEAD
git diff --stat main...HEAD
git diff main...HEAD -- src tests CMakeLists.txt
```

Check GC roots across allocations, stack deltas and underflow, integer overflow, diagnostic coordinates, every task test bullet, and unchanged fmt behavior. Add a failing regression for every confirmed defect before fixing it. Run the project formatting/line-length/artifact checks and standalone header probes for changed headers.

- [x] **Step 2: Verify static Release**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
```

Expected: all CTests and scripts pass.

- [x] **Step 3: Verify shared Debug**

```bash
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
```

Expected: all CTests and scripts pass, including shared-library consumers.

- [x] **Step 4: Update verified acceptance records and commit**

Mark only locally verified task checkboxes. Record exact CTest/script totals and header/artifact checks in the plan. Explicitly leave Linux, macOS, and ASAN unverified when unavailable.

```bash
git add docs src tests CMakeLists.txt
git commit -m "📝 docs(fstring): complete task 28"
```

- [x] **Step 5: Merge and clean up**

Confirm the main worktree is clean, merge with a non-fast-forward commit using `🔧 chore(fstring): merge task 28`, run merged-main Debug CTests and all scripts, record the merge if needed, then remove `.worktrees/task-28-fstring` and delete `task-28-fstring`. Do not push to a remote.
