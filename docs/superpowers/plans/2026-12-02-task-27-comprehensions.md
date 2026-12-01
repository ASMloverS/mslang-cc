# Task 27 Comprehensions Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver list and dict comprehensions with filtering, cascading loops, unpacking, nesting, scoped per-iteration bindings, and a complete set-comprehension bytecode pipeline with an explicit task-32 runtime placeholder.

**Architecture:** Compile every comprehension into inline loops in the current proto, using one implicit local scope and the task-26 iteration instructions. Add depth-addressed dict/set container-add opcodes; remove five unimplemented v0.3 concurrency placeholders so the opcode budget remains below 80.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-12-02-task-27-comprehensions-design.md` and the canonical contract in `docs/tasks/27-comprehensions.md`.

**Worktree:** `.worktrees/task-27-comprehensions`; branch `task-27-comprehensions`.

**Starting point:** `d319101`; Task 1 records the fresh baseline in this worktree.

**Execution record:** Implemented through commits `8f053b2` (container opcodes), `b83d750` (basic compilation), `97acfa7` (nested bindings and dict/set pipelines), and `0a593fc` (review hardening).

**Review:** Complete-diff review fixed the iterator/result stack order, reserved the `UNPACK` temporary stack slot, cleared the hidden iterator reference after reload, and rejected add-depth overflow. The actual AST stores `FOR` and `IF` as separate ordered clauses; the implementation follows that shape rather than the task's early per-for condition assumption.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 20/20 CTests and 347/347 scripts. Two changed headers pass standalone `/W4 /WX` probes; artifact, whitespace, line-width, and `git diff --check` checks pass. Linux, macOS, and ASAN remain unverified.

**Merge:** Merge commit `9b4a08c` is on `main`; the task worktree and development branch were deleted. Merged `main` also passes 20/20 Debug CTests and 347/347 scripts.

---

## File map

- Modify `src/compiler/ms_compiler.c`: comprehension expression dispatch, recursive clause emission, target binding, filtering, stack accounting, and per-level upvalue closing.
- Modify `src/compiler/ms_scope.{c,h}`: find the lowest captured local at or after a level's target-slot base.
- Modify `src/vm/ms_opcode.{c,h}`: opcode budget, `MS_OP_DICT_ADD`/`MS_OP_SET_ADD` encodings and names.
- Modify `src/vm/ms_vm.c`: dict insertion and explicit set-placeholder execution.
- Modify `tests/c/test_opcode.c`, `test_compiler.c`, `test_vm.c`: low-level metadata, bytecode, stack-depth, execution, and error-path invariants.
- Create `tests/ms/comprehensions/`: all acceptance fixtures from the task contract.
- Modify `docs/tasks/27-comprehensions.md`, `docs/tasks/README.md`, the design, and this plan: actual AST adaptation, final status, and verification evidence.

Run commands from the worktree root. Keep all generated files below `build/`; use `build/release/` and `build/shared/` for additional configurations.

### Task 1: Baseline and acceptance fixtures

**Files:**
- Create: `tests/ms/comprehensions/*.ms`, required `.exit` files, and `set_comp_placeholder.err`
- Modify: this plan

- [x] **Step 1: Configure and test the untouched baseline**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Baseline result at `d319101`: Windows MSVC Debug passed 20/20 CTests and 333/333 scripts.

- [x] **Step 2: Add list, cascading, unpacking, and negative fixtures**

Create `list_basic.ms`, `list_filter.ms`, `list_multi_for.ms`, and `unpack.ms` using self-checking assertions. Include these exact behaviors:

```ms
assert([x * x for x in [1, 2, 3]] == [1, 4, 9])
assert([x for x in []] == [])
assert([x for x in [-2, 0, 3] if x > 0] == [3])
assert([x for x in [1, 2] if false] == [])
assert([x + y for x in [1, 2] for y in [10, 20]] == [11, 21, 12, 22])
assert([y for row in [[1, 2], [3]] for y in row] == [1, 2, 3])
assert([x + y + z for x in [1] for y in [2] for z in [3]] == [6])
assert([x for x in [0, 1, 2] if x > 0 for y in [1] if y > 0] == [1, 2])
assert([k for k, v in {"a": 1, "b": 2}] == ["a", "b"])
assert([i + x for i, x in enumerate([10, 20])] == [10, 21])
assert([a + b for a, b in [[1, 2], [3, 4]]] == [3, 7])
```

Add complex element calls, conditional expressions, indexing, string elements, outer-variable filters, and per-level filters to the corresponding files. End each positive fixture with a distinctive `print` and add matching `.out` only when the suite's existing convention requires output validation; otherwise rely on assertions and the exit code.

Create `comp_non_iterable.ms` with `values := [x for x in 42]`, `comp_unpack_arity.ms` with `values := [a + b for a, b in [[1, 2, 3]]]`, and a `.exit` containing `1` for each.

- [x] **Step 3: Add dict, nesting, scope, closure, and set fixtures**

Create `dict_basic.ms`, `dict_filter.ms`, `nested.ms`, `scope.ms`, and `closure_capture.ms` with these assertions plus the contract's insertion-order and three-level nesting cases:

```ms
source := {"a": 1, "b": 2}
assert({k: v * 2 for k, v in source} == {"a": 2, "b": 4})
assert({k: v for k, v in source if v > 1} == {"b": 2})
assert({k: 0 for k, v in source if false} == {})
assert([[y * y for y in row] for row in [[1, 2], [3]]] == [[1, 4], [9]])
assert([y for row in [[1, 2]] for y in [v * 2 for v in row]] == [2, 4])
x := 100
assert([x * 2 for x in [1, 2]] == [2, 4])
assert(x == 100)
assert([x for x in [1] for x in [2]] == [2])
functions := [(lambda: x) for x in [1, 2, 3]]
assert(functions[0]() == 1 and functions[1]() == 2 and functions[2]() == 3)
```

Use both accepted dict-comprehension bracket and brace forms. Verify duplicate keys replace values without changing first insertion order by comparing `keys()`. Add an outer `for` containing a comprehension followed by working `break` and `continue` statements.

Create `dict_unhashable_key.ms` with `result := {[k]: 1 for k in [1]}`, `comp_var_leak.ms` reading `x` after `[x for x in [1]]`, and `set_comp_placeholder.ms` with `result := {x for x in [1, 2]}`. Give all three `.exit` files containing `1`; give the set fixture `.err` containing `set type not implemented (task 32)`.

- [x] **Step 4: Run new fixtures and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/*.ms"
```

Expected: all 14 new fixtures fail because comprehension expression compilation is still rejected; do not skip or weaken them.

- [x] **Step 5: Commit the acceptance tests and plan**

```bash
git add docs/superpowers/plans/2026-12-02-task-27-comprehensions.md docs/superpowers/specs/2026-12-02-task-27-comprehensions-design.md tests/ms/comprehensions
git commit -m "✅ test(comprehension): add task 27 acceptance fixtures"
```

### Task 2: Container-add opcodes and VM behavior

**Files:**
- Modify: `src/vm/ms_opcode.c`, `src/vm/ms_opcode.h`, `src/vm/ms_vm.c`
- Test: `tests/c/test_opcode.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write failing metadata and execution tests**

In `test_opcode.c`, require `MS_OP_COUNT == 77`, exclude the two new v0.2 opcodes from the v0.1 subset, remove the five retired concurrency placeholders from the exclusion list, and assert:

```c
MS_ASSERT_EQ(0, strcmp(msOpName(MS_OP_DICT_ADD), "MS_OP_DICT_ADD"));
MS_ASSERT_EQ(MS_OPFMT_ABC, msOpFormatOf(MS_OP_DICT_ADD));
MS_ASSERT_EQ(0, strcmp(msOpName(MS_OP_SET_ADD), "MS_OP_SET_ADD"));
MS_ASSERT_EQ(MS_OPFMT_ABC, msOpFormatOf(MS_OP_SET_ADD));
```

In `test_vm.c`, follow the existing append fixture pattern: emit `BUILD_DICT 0`, key/value constants, `DICT_ADD 1`, and `RETURN`; assert the resulting dict contents. Add a nested-depth case with an unrelated stack value between dict and key, duplicate-key replacement/order, an unhashable key, invalid depths, and wrong target types. Emit `BUILD_SET 0` and separately `SET_ADD 1`; assert `MS_ERROR_RUNTIME` and the exact task-32 message.

- [x] **Step 2: Build and run the new tests red**

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
```

Expected: compilation fails because `MS_OP_DICT_ADD` and `MS_OP_SET_ADD` are not defined.

- [x] **Step 3: Add opcodes within the 80-opcode budget**

Remove `MS_OP_SPAWN`, `MS_OP_AWAIT`, `MS_OP_CHAN_NEW`, `MS_OP_CHAN_SEND`, and `MS_OP_CHAN_RECV`, which have no VM implementation. Append `MS_OP_DICT_ADD` and `MS_OP_SET_ADD` after `MS_OP_NOP`, preserving every implemented opcode's numeric value. Add their `opInfoTable` entries and remove the retired entries:

```c
[MS_OP_DICT_ADD] = { "MS_OP_DICT_ADD", MS_OPFMT_ABC },
[MS_OP_SET_ADD] = { "MS_OP_SET_ADD", MS_OPFMT_ABC },
```

- [x] **Step 4: Implement dict addition and set placeholders**

Use `A` as the target depth after operands are popped. For `DICT_ADD`, require `A >= 1` and `A + 2` available evaluation slots, locate the dict at `stackTop - (A + 2)`, call `msDictSetValue` with the top two values, refresh `frame` after the call, and pop key/value only on success. All objects remain rooted by the evaluation stack.

Add separate `BUILD_SET` and `SET_ADD` branches that call:

```c
msRaiseRuntimeError(L, "set type not implemented (task 32)");
result = msVmPropagatedErrorAt(L, frame);
```

- [x] **Step 5: Run focused and regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "containers/*.ms"
```

Expected: focused C tests and all existing container scripts pass; comprehension scripts remain red until compiler dispatch is added.

- [x] **Step 6: Commit VM support**

```bash
git add src/vm/ms_opcode.c src/vm/ms_opcode.h src/vm/ms_vm.c tests/c/test_opcode.c tests/c/test_vm.c
git commit -m "✨ feat(vm): add comprehension container opcodes"
```

### Task 3: Basic list comprehensions and filters

**Files:**
- Modify: `src/compiler/ms_compiler.c`, `src/compiler/ms_scope.c`, `src/compiler/ms_scope.h`
- Test: `tests/c/test_compiler.c`, `tests/ms/comprehensions/list_basic.ms`, `list_filter.ms`

- [x] **Step 1: Add failing bytecode assertions**

Compile `values := [x * x for x in xs]` and `values := [x for x in xs if x > 0]`; assert successful compilation and subsequences containing:

```c
MS_OP_GET_ITER, MS_OP_STORE_LOCAL, MS_OP_BUILD_LIST, MS_OP_LOAD_LOCAL,
MS_OP_LOAD_NIL, MS_OP_STORE_LOCAL, MS_OP_ITER_NEXT, MS_OP_STORE_LOCAL,
MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_MUL, MS_OP_APPEND
```

For the filtered form, locate `JUMP_IF_FALSE` and verify its target is the back-edge region. Assert `APPEND A == 2`, `stackSize` covers result/iterator/value peaks, and the loop variable is not visible to a following expression. Run `ctest --test-dir build -R test_compiler --output-on-failure` and confirm the existing E307 rejection causes the failure.

- [x] **Step 2: Implement scope capture lookup and the basic compiler template**

Add this internal scope query and its implementation, returning `-1` when no captured local exists at or after `base`:

```c
int msScopeCapturedBaseFrom(const struct MsScopeCtx* ctx, int base);
```

Add forward declarations and expression dispatch for all three comprehension AST kinds to one `msCompilerCompileComprehension` function. Validate the first clause is `MS_AST_FOR`; compile its iterable and `GET_ITER` before `msCompilerPushScope`, then emit `BUILD_LIST 0`, `BUILD_DICT 0`, or `BUILD_SET 0` according to `node->kind`.

Implement a recursive level helper that assumes the current iterator is already on the stack, declares identifier targets, emits `ITER_NEXT`, stores one target directly or emits `UNPACK` plus reverse stores, compiles following `IF` clauses into a jump-patch list, and emits the element at the final level. For this task, the final list path is:

```c
msCompilerCompileExpr(c, node->as.comprehension.elem);
msCompilerEmitABC(c, MS_OP_APPEND, (uint8_t)(levelCount + 1), 0, -1);
```

`levelCount` is one at the outermost level and increases after each nested `FOR`. The result stays below every iterator, so the add depth is `levelCount + 1`; a hidden local is used only to place the outer iterator above the newly built result.

- [x] **Step 3: Patch filter, loop-exit, and scope stack depths**

Patch every filter jump to the current level's back-edge region with the iterator/result depth restored. Before patching `ITER_NEXT`'s exhaustion target, subtract the compile-time success value and restore the depth from before that iterator; no runtime `POP` is needed because exhaustion already removes it. After the outermost exhaustion, call `msCompilerPopScope`, leaving exactly the result container.

Initially close upvalues from the current level's target base before each back edge; Task 4 adds the capture-specific regression coverage. Do not call `msCompilerLoopEnter`: expression clauses cannot contain loop statements.

- [x] **Step 4: Run basic scripts and compiler regressions**

```bash
cmake --build build
ctest --test-dir build -R test_compiler --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/list_basic.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/list_filter.ms"
```

Expected: both scripts and all compiler C tests pass.

- [x] **Step 5: Commit basic compilation**

```bash
git add src/compiler/ms_compiler.c src/compiler/ms_scope.c src/compiler/ms_scope.h tests/c/test_compiler.c
git commit -m "✨ feat(compiler): compile filtered list comprehensions"
```

### Task 4: Cascading, unpacking, nesting, and per-iteration captures

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/comprehensions/list_multi_for.ms`, `unpack.ms`, `nested.ms`, `scope.ms`, `closure_capture.ms`, negative scope/unpack fixtures

- [x] **Step 1: Add failing nested bytecode and closure regressions**

Compile `[x + y for x in xs for y in ys]` and assert two `GET_ITER`/`ITER_NEXT` pairs and `APPEND A == 3`. Compile a dict/list source with multiple targets and assert `UNPACK` plus reverse stores. Compile `[(lambda: x) for x in xs]` and a two-level capture where only the outer `x` is captured; assert inner back edges do not close the outer slot and outer back edges close from their own target base. Assert three-level `stackSize` and that outer `break`/`continue` bytecode still targets the statement loop.

Run the focused C test and new scripts; expected failures are missing recursive clause support or incorrect capture-slot behavior.

- [x] **Step 2: Complete recursive FOR and IF consumption**

For each subsequent `MS_AST_FOR`, compile its iterable at runtime on every outer iteration, emit `GET_ITER`, then recurse with `levelCount + 1`. Consume all `MS_AST_IF` nodes before the next `FOR` as filters for the current level. Validate target counts `1..255`, reject non-identifier targets with the existing E301 style, support star targets through the same `UNPACK` operands as for-in, and destroy every jump-patch list on all exits.

Emit key/value only for dict nodes and use the selected add opcode at the innermost level. Nested comprehensions naturally re-enter the top-level helper and push their own scope.

- [x] **Step 3: Verify cascading, unpacking, nesting, scope, and captures**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/list_multi_for.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/unpack.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/nested.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/scope.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/closure_capture.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/comp_*.ms"
```

Expected: all selected positive and negative fixtures pass, including each closure returning its own iteration value and `comp_var_leak.ms` exiting 1.

- [x] **Step 4: Commit complete list semantics**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c tests/ms/comprehensions
git commit -m "✨ feat(compiler): support nested comprehension bindings"
```

### Task 5: Dict and set comprehension pipelines

**Files:**
- Modify: `src/compiler/ms_compiler.c` if earlier tasks left dict/set emission incomplete
- Test: `tests/c/test_compiler.c`, `tests/ms/comprehensions/dict_*.ms`, `dict_unhashable_key.ms`, `set_comp_placeholder.ms`

- [x] **Step 1: Add and run failing dict/set bytecode assertions**

Compile `{k: v for k, v in source}` and `{x for x in xs}`. Assert `BUILD_DICT 0`, key-before-value evaluation, `DICT_ADD A == levelCount + 1`, `BUILD_SET 0`, and `SET_ADD A == levelCount + 1`. Run `ctest --test-dir build -R test_compiler --output-on-failure`; fix only missing or incorrect emission revealed by these assertions.

- [x] **Step 2: Run all dict/set behavior and negative cases**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/dict_*.ms"
python run_tests.py --mslang build/mslang.exe --filter "comprehensions/set_comp_placeholder.ms"
```

Expected: dict conversion, filtering, duplicate-key order, and unhashable-key behavior pass; set compilation succeeds and runtime exits 1 with the exact placeholder message.

- [x] **Step 3: Commit dict/set integration**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c
git commit -m "✨ feat(compiler): emit dict and set comprehensions"
```

### Task 6: Review, complete verification, and task records

**Files:**
- Modify: any files needed for confirmed review findings
- Modify: `docs/tasks/27-comprehensions.md`, `docs/tasks/README.md`, this plan

- [x] **Step 1: Review the complete diff against every acceptance item**

Check AST clause handling, outer-iterable scope, repeated inner iterable evaluation, all jump targets, add depths, target shadowing, per-level capture closure, stack maxima, invalid bytecode errors, GC rooting, and exact set errors. Add a failing regression for each confirmed defect before fixing it; do not make unrelated changes.

- [x] **Step 2: Run complete Debug verification**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
python tools/check_build_artifacts.py .
git diff --check
```

Expected: 20/20 CTests and 347/347 scripts pass. Compile every changed header standalone with MSVC `/W4 /WX`, writing objects and PDB only below `build/`. Check changed C/MS lines for the 120-column limit and trailing whitespace.

- [x] **Step 3: Run Release and shared Debug verification**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
```

Expected: each configuration passes 20/20 CTests and 347/347 scripts. Record exact results; do not claim Linux, macOS, or sanitizer coverage that was not run.

- [x] **Step 4: Update task records and plan evidence**

Change task 27 status to `✅` in the task file and index. Check only acceptance items actually verified; leave cross-platform items explicitly unchecked with a Windows-only verification note. Mark executed plan steps `[x]`, record commits and any code-level deviations, and preserve the explicit set-placeholder and opcode-budget decisions.

- [x] **Step 5: Commit verified implementation records**

```bash
git add docs/tasks/27-comprehensions.md docs/tasks/README.md docs/superpowers/plans/2026-12-02-task-27-comprehensions.md
git commit -m "📝 docs(comprehension): complete task 27"
```

- [x] **Step 6: Merge and clean up after a final clean-status check**

From the main worktree, confirm no uncommitted user changes, merge `task-27-comprehensions` with a concise conventional merge commit, remove the task worktree, and delete the local development branch:

```bash
git status --short --branch
git merge --no-ff task-27-comprehensions -m "🔧 chore(comprehension): merge task 27"
git worktree remove .worktrees/task-27-comprehensions
git branch -d task-27-comprehensions
```

Expected: `main` contains the verified task, the development branch and worktree are gone, and both worktrees have no task-generated uncommitted files. Run the standard Debug CTest and script suite once on merged `main` before reporting completion.
