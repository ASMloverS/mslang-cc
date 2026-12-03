# Task 30 Slicing Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Compile and execute Python-style list and Unicode string slices, including list slice assignment, deletion, and consistent indexing errors.

**Architecture:** Add one shared slice-normalization and sequence-operation module, then connect `MS_AST_SLICE` to three stack opcodes. Reuse existing list capacity management, UTF-8 decoding, iteration, GC roots, compiler emission, and VM error propagation rather than introducing parallel mechanisms.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-12-03-task-30-slicing-design.md` and `docs/tasks/30-slicing.md`.

**Worktree:** `.worktrees/task-30-slicing`; branch `task-30-slicing`.

**Starting point:** `e1ac1b9`; the untouched parent `8c0fae2` passed 21/21 CTests and 380/380 scripts.

**Execution record:** Acceptance fixtures were committed in `c7ce2a9`, shared read slicing in `3f49d8f`, and list mutation in `f5611ee`. The final review added integer-extreme slices and allocation-injection coverage for mismatch errors.

**Review:** The read-stage string crash exposed and fixed negative-step output bounds. The mutation review exposed and fixed OOM being replaced by `MS_ERROR_RUNTIME` when creating an extended-slice mismatch exception. Fixture corrections aligned `BUILD_LIST` with its A operand, compile failures with exit code 2, and the custom countdown with its actual three yielded values.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 21/21 CTests and 389/389 scripts. Standalone `/W4 /WX` probes pass for the four changed internal headers. Artifact, UTF-8/LF, whitespace, and C/MS line-width checks pass. Linux, macOS, and ASAN remain unverified.

**Merge:** Merge commit `116489c` is on `main`; merged `main` passes 21/21 Debug CTests and 389/389 scripts. The task worktree and development branch were deleted.

---

## File map

- Create `src/object/ms_slice.{c,h}`: normalized ranges plus list/string slice operations.
- Modify `src/object/ms_list.{c,h}`: expose internal capacity reservation and retain existing indexing behavior.
- Modify `src/object/ms_str_op.{c,h}`: map a Unicode code-point index to a UTF-8 byte offset.
- Modify `src/parser/ms_parser.c`: accept slices as ordinary assignment and deletion targets.
- Modify `src/compiler/ms_compiler.c`: emit slice reads, assignments, and deletions; reject augmented slice assignment.
- Modify `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`: add two opcodes and implement all three stack operations.
- Modify `CMakeLists.txt`: compile the new object module into every library configuration.
- Modify `tests/c/test_parser.c`, `test_opcode.c`, `test_compiler.c`, `test_vm.c`: pin target grammar, metadata, bytecode shape, and VM failures.
- Create `tests/ms/slicing/`: all acceptance fixtures from the task contract plus GC and evaluation-order coverage.
- Modify `docs/tasks/05-bytecode-proto.md`, `docs/language/08-vm-internals.md`, `docs/tasks/30-slicing.md`, `docs/tasks/README.md`, the design, and this plan with the final instruction contract and verified evidence.

Run commands from the worktree root. Keep generated files below `build/`; run manual compiler probes from `build/` with `/Fo` and `/Fd` pointing there.

### Task 1: Acceptance fixtures and red baseline

**Files:**
- Create: `tests/ms/slicing/*.ms` and required companions
- Modify: this plan

- [x] **Step 1: Add list and string slice acceptance scripts**

Create `list_basic.ms`, `list_negative_step.ms`, and `str_slice.ms`. Use only declared local lists, built-in `assert`, and a final distinctive print. Include these exact representative assertions and every boundary listed in the task document:

```ms
xs := [0, 1, 2, 3, 4]
assert(xs[1:3] == [1, 2])
assert(xs[::2] == [0, 2, 4])
assert(xs[::-1] == [4, 3, 2, 1, 0])
assert(xs[-99:99] == xs)
assert(xs[99:] == [])
copy := xs[:]
assert(copy == xs)
assert(copy is not xs)
assert("héllo"[1:3] == "él")
assert("héllo"[1] == "é")
assert("héllo"[-1] == "o")
assert("héllo"[::-1] == "olléh")
print("ok: slicing basics")
```

Use separate final prints matching each filename. Cover omitted components, empty inputs, empty ranges, positive and negative out-of-range bounds, negative steps, and nested list element sharing.

- [x] **Step 2: Add mutation, error, compiler-form, and GC scripts**

Create `slice_assign.ms`, `slice_assign_step.ms`, `errors.ms`, `compile_forms.ms`, and `gc_pressure.ms`. Pin shrinking, equal-length and growing replacement, insertion at an empty range, clearing, self-assignment, `range` and custom-iterator right-hand sides, contiguous and stepped deletion, reverse assignment, both extended-size mismatches, zero step, every non-int component, dict/instance/range slice reads, str slice mutation/deletion, and list/str index exceptions.

Use this caught-exception pattern so an absent exception fails explicitly:

```ms
func rejectsZeroStep() {
    xs := [0, 1, 2]
    try {
        xs[::0]
    } except ValueError {
        return
    }
    assert(false)
}
```

In `compile_forms.ms`, use functions returning the target and each component to assert exactly-once evaluation and the specified assignment order: right-hand side, target, start, stop, step. Include `m["k"][1:3]`, `f()[::2]`, and `xs[f():g():h()]`. In `gc_pressure.ms`, repeatedly slice and self-assign lists containing newly allocated long strings, then verify all elements after forced allocations.

Add `compile_augmented.ms` with `xs := [1, 2]` followed by `xs[:] += [3]`, a `.exit` containing `2`, and a `.err` containing `unsupported augmented assignment target`.

- [x] **Step 3: Add failing parser, opcode, and compiler tests**

In `test_parser.c`, compile ordinary assignment and deletion of `xs[1:]` and assert an `MS_AST_SLICE` target; keep augmented assignment rejection in the compiler suite. In `test_opcode.c`, change the expected totals to 82 opcodes and 19 non-v0.1 entries, retain the 63-entry v0.1 subset, and assert both new names and ABC formats:

```c
MS_ASSERT_EQ(0, strcmp(msOpName(MS_OP_SET_SLICE), "MS_OP_SET_SLICE"));
MS_ASSERT_EQ(MS_OPFMT_ABC, msOpFormatOf(MS_OP_SET_SLICE));
MS_ASSERT_EQ(0, strcmp(msOpName(MS_OP_DEL_SLICE), "MS_OP_DEL_SLICE"));
MS_ASSERT_EQ(MS_OPFMT_ABC, msOpFormatOf(MS_OP_DEL_SLICE));
```

In `test_compiler.c`, compile `xs[1::2];`, `xs[:] = ys;`, and `del xs[::-1]`. Assert operand order, three `LOAD_NIL` instructions for `xs[:]`, terminal `SLICE`/`SET_SLICE`/`DEL_SLICE` instructions, and maximum stack depths 4, 5, and 4; the emitted operations use respective deltas `-3`, `-5`, and `-4`. Assert `xs[:] += ys` produces `MS_ERROR_SYNTAX` and diagnostic code 307.

- [x] **Step 4: Run the new tests red**

```bash
cmake --build build
ctest --test-dir build -R "test_(parser|opcode|compiler)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "slicing/*.ms"
```

Expected: C compilation fails because the two opcodes are absent. If only the script run is possible first, every positive slicing script fails at the generic unsupported-expression diagnostic, and the augmented fixture passes only after the new compiler rejection is wired correctly.

- [x] **Step 5: Commit the red acceptance tests and plan**

```bash
git add docs/superpowers/plans/2026-12-03-task-30-slicing.md tests/c/test_parser.c tests/c/test_opcode.c tests/c/test_compiler.c tests/ms/slicing
git commit -m "✅ test(slicing): add task 30 acceptance coverage"
```

### Task 2: Shared normalization and read slicing

**Files:**
- Create: `src/object/ms_slice.{c,h}`
- Modify: `CMakeLists.txt`, `src/object/ms_list.{c,h}`, `src/object/ms_str_op.{c,h}`
- Modify: `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`, `src/compiler/ms_compiler.c`
- Test: `tests/c/test_vm.c`, `tests/ms/slicing/{list_basic,list_negative_step,str_slice}.ms`

- [x] **Step 1: Add failing VM read-slice tests**

In `test_vm.c`, add hand-built protos that execute list and Unicode string slices and return the selected value. Include `nil` components and negative steps. Add malformed-stack cases for all three slice opcodes and assert `MS_ERROR_RUNTIME` without writing outside the frame. Run:

```bash
cmake --build build
ctest --test-dir build -R test_vm --output-on-failure
```

Expected: compilation fails until the opcode and VM branches exist; existing tests must remain unchanged and green once the new cases compile.

- [x] **Step 2: Implement normalization with exact boundary formulas**

Add the self-contained header:

```c
struct MsSliceRange {
  int64_t start;
  int64_t stop;
  int64_t step;
  int64_t length;
};

bool msSliceUnpack(MsState* L, int64_t len, struct MsObject* start, struct MsObject* stop,
    struct MsObject* step, struct MsSliceRange* out);
struct MsObject* msListSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range);
MsResult msListSetSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range,
    struct MsObject* src);
MsResult msListDelSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range);
struct MsObject* msStrSlice(MsState* L, struct MsString* string, const struct MsSliceRange* range);
```

Use `msObjectTag(component) == MS_TYPE_NIL` for omitted values and `MS_TYPE_INT` plus `msIntWordValue` for explicit values. Raise exactly `slice indices must be integers or nil` and `slice step cannot be zero`. For positive steps, normalize negatives by adding `len`, clamp to `[0, len]`, and compute `(stop - start + step - 1) / step` only when `stop > start`. For negative steps, distinguish omitted stop from explicit `-1`, clamp explicit bounds to `[-1, len - 1]`, and compute `(start - stop - step - 1) / (-step)` only when `stop < start`. Assert `len >= 0`, non-null output, and the selected-index invariant.

- [x] **Step 3: Implement list and Unicode string read operations**

Extract this capacity helper from `msListAppendValue` without changing its growth policy:

```c
MsResult msListReserve(MsState* L, struct MsList* list, int64_t capacity);
```

It must reject negative or unrepresentable capacities through the existing OOM path, preserve the old buffer on failure, account only for newly allocated bytes, and leave `len` unchanged. `msListSlice` creates `msNewList(L, range->length)`, copies a contiguous range with `memcpy` when `step == 1`, otherwise iterates `start + i * step`, and sets the result length to exactly `range->length`.

Add the UTF-8 helper:

```c
size_t msUtf8RuneToByteIndex(const char* s, size_t len, size_t runeIndex);
```

It decodes until the requested code point and returns `len` when the index is at or beyond the end. Make `msVmStringGet` use it while preserving its current IndexError behavior. `msStrSlice` returns the original object when the normalized range covers every code point, uses two byte-offset lookups for `step == 1`, and gathers selected UTF-8 segments for other steps. Check every allocation-size addition and multiplication, free temporary storage on every exit, and convert allocation failure through `msStateSetOom`.

Add `src/object/ms_slice.c` to `MSLANG_SOURCES` immediately after `ms_list.c`.

- [x] **Step 4: Connect read bytecode and VM execution**

Insert `MS_OP_SET_SLICE` and `MS_OP_DEL_SLICE` immediately after `MS_OP_SLICE`, with matching ABC metadata entries. Add a compiler helper with this exact emission behavior:

```c
static void msCompilerCompileSliceParts(struct MsCompiler* c, const struct MsAst* node) {
  msCompilerCompileExpr(c, node->as.slice.target);
  const struct MsAst* parts[] = {node->as.slice.start, node->as.slice.stop, node->as.slice.step};
  for (size_t i = 0; i < MS_ARRAY_LEN(parts); ++i) {
    if (parts[i] == NULL) {
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    } else {
      msCompilerCompileExpr(c, parts[i]);
    }
  }
}
```

Call it from `MS_AST_SLICE` and emit `MS_OP_SLICE` with delta `-3`. In the VM, require four evaluation values, unpack against list length or string code-point count, call the matching object function, refresh `frame` after allocations, propagate errors, and replace the four inputs with one result. All other target types raise `not subscriptable with slice` as TypeError.

- [x] **Step 5: Run focused read tests and regression suites**

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "slicing/list_*.ms"
python run_tests.py --mslang build/mslang.exe --filter "slicing/str_slice.ms"
python run_tests.py --mslang build/mslang.exe --filter "containers/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/*.ms"
```

Expected: opcode, VM, read-only slicing, container, and iteration tests pass. Parser/compiler target-shape and mutation-only fixtures remain red until Task 3.

- [x] **Step 6: Commit read slicing**

```bash
git add CMakeLists.txt src tests/c/test_vm.c tests/ms/slicing
git commit -m "✨ feat(slicing): implement list and string slice reads"
```

### Task 3: List slice assignment and deletion

**Files:**
- Modify: `src/object/ms_slice.c`, `src/parser/ms_parser.c`, `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`
- Test: `tests/c/test_compiler.c`, `tests/c/test_vm.c`, `tests/ms/slicing/`

- [x] **Step 1: Confirm mutation and grammar tests fail for the intended reason**

```bash
cmake --build build
ctest --test-dir build -R "test_(parser|compiler|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "slicing/slice_assign*.ms"
python run_tests.py --mslang build/mslang.exe --filter "slicing/errors.ms"
```

Expected: ordinary slice assignment/deletion fail at parser target validation or missing compiler/VM mutation paths; read-only and wrong-type assertions remain valid. Do not change expected exception types to make a failure disappear.

- [x] **Step 2: Collect arbitrary iterables before touching the destination**

Implement a file-static collector in `ms_slice.c` using this root pattern:

```c
size_t rootDepth = L->gc.rootCount;
struct MsObject* items = msNewList(L, 0);
MsResult result = items == NULL ? MS_ERROR_OOM : msVmRootPush(L, items);
struct MsObject* iterator = NULL;
if (result == MS_OK) {
  result = msIterGetIter(L, src, &iterator);
}
if (result == MS_OK) {
  result = msVmRootPush(L, iterator);
}
while (result == MS_OK) {
  struct MsObject* value = NULL;
  bool hasValue = false;
  result = msIterNext(L, iterator, &value, &hasValue);
  if (result != MS_OK || !hasValue) {
    break;
  }
  result = msVmRootPush(L, value);
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)items, value);
    msVmRootPop(L);
  }
}
while (L->gc.rootCount > rootDepth) {
  msVmRootPop(L);
}
```

Return the rooted temporary list only after successful complete collection; on failure return `NULL` with the original exception intact. This snapshot is mandatory for `xs[:] = xs` and for custom iterators that mutate their source.

- [x] **Step 3: Implement contiguous and extended mutation algorithms**

For `step == 1`, let `oldLen = range->length` and `newLen = items->len`. Reserve `list->len - oldLen + newLen` before moving data, move the tail from `range->start + oldLen` to `range->start + newLen`, copy all collected items into the selected range, null newly unused tail slots on shrink, and update `list->len` exactly once.

For `step != 1`, reject unequal lengths with:

```c
msRaiseValueError(L, "attempt to assign sequence of size %lld to extended slice of size %lld",
    (long long)newLen, (long long)range->length);
```

Otherwise assign `items->items[i]` to `list->items[range->start + i * range->step]`. Keep `r->step < 0` indexing within the normalized bounds.

For deletion, use `memmove` for step 1. For other steps, scan source indices from 0 to the old length, advance a separate selected-index cursor, copy survivors to a monotonically increasing write index, then null the old tail and reduce `len` by `range->length`. No mutation function may shrink capacity or free element objects.

- [x] **Step 4: Connect assignment and deletion grammar, bytecode, and VM**

Extend the parser predicate to:

```c
return node->kind == MS_AST_IDENT || node->kind == MS_AST_INDEX || node->kind == MS_AST_SLICE
    || node->kind == MS_AST_ATTR;
```

Add a single-target `MS_AST_SLICE` assignment branch beside indexed assignment. Require one RHS, compile the RHS first, call `msCompilerCompileSliceParts`, and emit `SET_SLICE` with delta `-5`. Add the analogous deletion branch with `DEL_SLICE` and delta `-4`. Leave the augmented compiler branch limited to identifiers, attributes, and indices so code 307 remains the rejection.

In the VM, `SET_SLICE` requires five values with value at `stackTop - 5`; `DEL_SLICE` requires four with target at `stackTop - 4`. Only a list target is legal. Unpack against the list length before collection, invoke the corresponding mutation, refresh `frame`, propagate exceptions, and remove all five or four inputs on success. Other targets raise TypeError and leave normal unwinding to the VM.

- [x] **Step 5: Run the full slicing suite and Debug regression**

```bash
cmake --build build
python run_tests.py --mslang build/mslang.exe --filter "slicing/*.ms"
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: all slicing fixtures, all 21 CTests, and all existing scripts pass. Record exact totals in this plan.

- [x] **Step 6: Commit mutation support**

```bash
git add src/object/ms_slice.c src/parser/ms_parser.c src/compiler/ms_compiler.c src/vm/ms_vm.c tests
git commit -m "✨ feat(slicing): support list slice mutation"
```

### Task 4: Review, cross-configuration verification, documentation, and merge

**Files:**
- Modify: `docs/tasks/05-bytecode-proto.md`, `docs/language/08-vm-internals.md`, `docs/tasks/30-slicing.md`, `docs/tasks/README.md`, design, plan, and any code with confirmed review findings

- [x] **Step 1: Review the complete diff and add red regressions for confirmed defects**

```bash
git diff --check main...HEAD
git diff --stat main...HEAD
git diff main...HEAD -- src tests CMakeLists.txt
```

Check every task bullet against a concrete test. Inspect arithmetic overflow, empty and negative ranges, explicit versus omitted negative stop, self-assignment, iterator exceptions, GC roots, list tail clearing, string allocation cleanup, stack underflow, frame refresh, single-evaluation order, and unchanged dict/range/index behavior. For each confirmed defect, add a focused failing script or C assertion, observe it fail, then apply the minimal fix and rerun the complete slicing suite.

Check all changed files for UTF-8 without BOM, LF endings, trailing whitespace, 120-column C/MS lines, include guards, and generated files outside `build/`. Compile each new or changed public-internal header standalone from `build/` with `/W4 /WX`, `/Fo` under `build/`, and `/Fdbuild\vc140.pdb`.

- [x] **Step 2: Verify static Release**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
```

Expected: all CTests and scripts pass, including the artifact guard.

- [x] **Step 3: Verify shared Debug**

```bash
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
```

Expected: all CTests and scripts pass, including shared-library consumers.

- [x] **Step 4: Update verified acceptance records and commit**

Update the opcode contract to 82 entries, document the three stack shapes in task 05, add the two instructions to the VM internals list, and replace the obsolete 80-entry soft budget with the explicit 256-entry encoding limit. Mark task 30 and its index complete only for implemented behavior; leave Linux, macOS, and ASAN visibly unverified in the execution record. Record exact Debug, Release, and shared CTest/script totals and every review-only coverage addition.

```bash
git add docs src tests CMakeLists.txt
git commit -m "📝 docs(slicing): complete task 30"
```

- [x] **Step 5: Merge, verify main, and clean up**

Confirm the main worktree is clean and still at the expected base. From the main worktree:

```bash
git merge --no-ff task-30-slicing -m "🔧 chore(slicing): merge task 30"
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: merged `main` passes all CTests and scripts. Record the merge in the plan if needed with a concise English docs commit. Remove `.worktrees/task-30-slicing` with `git worktree remove`, delete `task-30-slicing` with `git branch -d`, and confirm `git worktree list` plus `git branch --list task-30-slicing` show neither remains. Do not push to a remote.
