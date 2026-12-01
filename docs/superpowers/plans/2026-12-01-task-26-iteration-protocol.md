# Task 26 Iteration Protocol Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** Deliver native and script-defined iteration, complete for-in compilation, generic unpacking, lazy ranges, and all task-26 iteration builtins without regressing existing object, closure, exception, or container behavior.

**Architecture:** Add one native iterator/range module and route every protocol consumer through `msIterGetIter`/`msIterNext`. Reuse the existing magic-method, call, GC-root, loop-context, and exception paths; extend the current bytecode and compiler rather than creating a parallel execution mechanism.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-12-01-task-26-iteration-protocol-design.md` and the canonical contract in `docs/tasks/26-iteration-protocol.md`.

**Worktree:** `.worktrees/task-26-iteration-protocol`; branch `task-26-iteration-protocol`.

**Starting point:** `16e9928`; Task 1 establishes a fresh baseline in this worktree.

**Execution record:** Implemented through commits `db5c5cf` (native protocol objects), `acc371f` (loops and lazy builtins), `cc3c6b5` (review boundaries), and `deca881` (80-opcode budget).

**Review:** Complete-diff review added finally-crossing control flow, loop-unpack failure, range deletion/index errors, negative range extremes, keyword forms, and single-element keyed sorting. C-visible StopIteration uses the existing legacy-error-to-exception conversion because directly calling `msVmRaiseFmt` would unwind the active C builtin frame prematurely.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 20/20 CTests and 333/333 scripts. Four changed headers pass standalone `/W4 /WX` probes; artifact, whitespace, line-width, and `git diff --check` checks pass. Linux, macOS, and ASAN remain unverified.

**Merge:** Merge commit `7840dd7` is on `main`; the task worktree and development branch were deleted. Merged `main` also passes 20/20 Debug CTests and 333/333 scripts.

---

## File map

- Create `src/object/ms_iterator.{c,h}`: native iterator kinds, range storage/arithmetic, native and instance protocol dispatch, lazy adapter advancement.
- Modify `src/object/ms_object.{c,h}`: range tag/type names, iterator child marking, object sizes.
- Modify `src/object/ms_class.c`, `src/vm/ms_state_internal.h`, `src/gc/ms_gc.c`: native iterator `__next__` method lookup and rooting.
- Modify `src/vm/ms_builtin.c`: range replacement and eight iteration builtins, stable sorting, range length support.
- Modify `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`: GET_ITER, ITER_NEXT, generic UNPACK, POP, range indexing and immutable range errors.
- Modify `src/compiler/ms_compiler.c`: for-in scope, binding, loop exits, per-iteration upvalue closing, stack accounting.
- Modify `CMakeLists.txt`: compile the new iterator module.
- Modify `tests/c/test_opcode.c`, `test_object.c`, `test_vm.c`, `test_compiler.c`, `test_gc.c`: low-level protocol and bytecode invariants.
- Create `tests/ms/iteration/`: all acceptance fixtures from the task contract; update `tests/ms/builtin/range.ms`.
- Modify `docs/tasks/26-iteration-protocol.md`, `docs/tasks/README.md`, this plan: final status and evidence.

Run commands from the worktree root. Keep all generated files below `build/`; use `build/release/` and `build/shared/` for additional configurations.

### Task 1: Baseline and acceptance fixtures

**Files:**
- Create: `tests/ms/iteration/*.ms` and required `.exit` companions listed in `docs/tasks/26-iteration-protocol.md:250-263`
- Modify: `tests/ms/builtin/range.ms`
- Modify: this plan

- [x] **Step 1: Configure and test the untouched baseline**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: the MSVC Debug build, 20/20 CTests, and 319/319 scripts pass. Record actual totals beside this step.

Baseline result at `5f9ed04`: Windows MSVC Debug passed 20/20 CTests and 319/319 scripts.

- [x] **Step 2: Add the native protocol and for-in fixtures**

Write self-checking scripts using existing `assert` and `print`; do not use comprehensions, f-strings, slices, tuples, or testing modules. Representative `for_list.ms` content:

```ms
xs := [1, 2, 3]
seen := []
for x in xs {
    if x == 2 {
        continue
    }
    seen.append(x)
}
assert(seen == [1, 3])
for x in xs {
    if x == 2 {
        break
    }
}
assert(xs == [1, 2, 3])
empty := []
for x in empty {
    assert(false)
}
print("for list ok")
```

Add dict insertion-order pairs, Unicode str iteration, exact/star unpacking, scope escape, closure capture, nested loops, and finally-crossing break/continue cases from the contract. Give the undefined-loop-variable script `.exit` containing `1`, because the out-of-scope read is a runtime NameError.

- [x] **Step 3: Add custom iterator and exception fixtures**

Use this minimal protocol shape, then add independent-iterator, invalid-`__iter__`, non-StopIteration propagation, and loop-body StopIteration cases:

```ms
class Countdown {
    func __init__(self, n) { self.n = n }
    func __iter__(self) { return self }
    func __next__(self) {
        if self.n == 0 {
            raise StopIteration("done")
        }
        self.n = self.n - 1
        return self.n
    }
}
seen := []
for x in Countdown(3) {
    seen.append(x)
}
assert(seen == [2, 1, 0])
print("custom iterator ok")
```

- [x] **Step 4: Add range and lazy-builtin fixtures**

Cover `len`, positive/negative indexes, repeated iteration, empty ranges, `step == 0`, bool rejection, immutable indexing, `iter`/`next`, `zip()` empty behavior, map/filter laziness, stable keyed/reverse sorting, and reversed list/str/range. Representative range assertions:

```ms
r := range(2, 10, 3)
assert(type(r) == type(range(0)))
assert(len(r) == 3)
assert(r[0] == 2 && r[-1] == 8)
first := []
second := []
for x in r { first.append(x) }
for x in r { second.append(x) }
assert(first == [2, 5, 8] && second == first)
print("range ok")
```

- [x] **Step 5: Run new fixtures and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "iteration/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "builtin/range.ms"
```

Expected: failures include the existing `for-in iteration belongs to task 26` compiler error and missing iteration builtins. Do not skip or weaken fixtures.

- [x] **Step 6: Commit the acceptance tests and plan**

```bash
git add docs/superpowers/plans/2026-12-01-task-26-iteration-protocol.md tests/ms/iteration tests/ms/builtin/range.ms
git commit -m "✅ test(iteration): add task 26 acceptance fixtures"
```

### Task 2: Range tag and native iterator object model

**Files:**
- Create: `src/object/ms_iterator.c`, `src/object/ms_iterator.h`
- Modify: `src/object/ms_object.c`, `src/object/ms_object.h`, `CMakeLists.txt`
- Test: `tests/c/test_object.c`, `tests/c/test_gc.c`

- [x] **Step 1: Write failing object-model tests**

Add C tests that allocate each native kind and a range, assert tags/fields and exact range lengths, force GC with only an iterator rooted, and verify `source`/`aux` survive. Use this public-internal surface:

```c
typedef enum {
  MS_ITER_LIST, MS_ITER_DICT, MS_ITER_STR, MS_ITER_RANGE,
  MS_ITER_ENUMERATE, MS_ITER_ZIP, MS_ITER_MAP, MS_ITER_FILTER, MS_ITER_REVERSED
} MsIterKind;

struct MsObject* msIterNew(MsState* L, MsIterKind kind, struct MsObject* source);
struct MsObject* msRangeNew(MsState* L, int64_t start, int64_t stop, int64_t step);
int64_t msRangeLen(const struct MsRange* range);
MsResult msIterGetIter(MsState* L, struct MsObject* obj, struct MsObject** out);
MsResult msIterNext(MsState* L, struct MsObject* iter, struct MsObject** out, bool* hasValue);
```

Include exact unsigned-difference cases for positive/negative steps and verify `range(9223372036854775806, 9223372036854775807, 2)` advances once without signed overflow.

- [x] **Step 2: Build and confirm compilation failure**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc)" --output-on-failure
```

Expected: compilation fails because the iterator header, range tag, and constructors do not exist.

- [x] **Step 3: Implement tags, storage, constructors, and GC traversal**

Append `MS_TYPE_RANGE` after `MS_TYPE_C_TYPE`, change the count assertion to 21, and append `"MS_TYPE_RANGE"`/`"range"` to the two name arrays. Define `struct MsIterator` with `header`, `kind`, `source`, `aux`, `cursor`, `current`, `stop`, and `step`; define `struct MsRange` with `header`, `start`, `stop`, and `step`. Use `msObjectAlloc` and return `NULL` with `msStateSetOom` on allocation failure.

Use overflow-free length arithmetic:

```c
uint64_t count = 0;
if (range->step > 0 && range->start < range->stop) {
  uint64_t delta = (uint64_t)range->stop - (uint64_t)range->start;
  count = 1 + (delta - 1) / (uint64_t)range->step;
} else if (range->step < 0 && range->start > range->stop) {
  uint64_t delta = (uint64_t)range->start - (uint64_t)range->stop;
  uint64_t distance = (uint64_t)(-(range->step + 1)) + 1;
  count = 1 + (delta - 1) / distance;
}
```

Reject counts above `INT64_MAX` at range construction. Mark iterator `source` and `aux`; account for both concrete struct sizes; register `src/object/ms_iterator.c` in `MSLANG_SOURCES`.

- [x] **Step 4: Implement native list/dict/str/range advancement**

Initialize outputs before dispatch. Return `MS_OK` with `hasValue=false` on clean exhaustion and no exception. Use `msListLen`/`items`, `msDictNext`, `msUtf8DecodeRune`, and `msStringNew`; root dict keys/values and all values that remain live across allocation. After yielding a range value, only advance when the next mathematical value remains inside the interval; otherwise store `stop` as the exhausted state.

- [x] **Step 5: Run focused tests and native script checks**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc)" --output-on-failure
```

Expected: all focused C tests pass. Script fixtures remain red until builtins and VM instructions are connected.

- [x] **Step 6: Commit the native object model**

```bash
git add CMakeLists.txt src/object/ms_iterator.c src/object/ms_iterator.h src/object/ms_object.c src/object/ms_object.h tests/c/test_object.c tests/c/test_gc.c
git commit -m "✨ feat(iterator): add native iterator and range objects"
```

### Task 3: Protocol entry points and iter/next builtins

**Files:**
- Modify: `src/object/ms_iterator.c`, `src/object/ms_class.c`, `src/vm/ms_state_internal.h`, `src/gc/ms_gc.c`, `src/vm/ms_builtin.c`
- Test: `tests/ms/iteration/iter_next.ms`, `custom_iterator.ms`, `stop_iteration.ms`

- [x] **Step 1: Add low-level protocol tests and run them red**

Extend the C object tests to assert iterator identity, non-iterable TypeError, clean exhaustion without `L->error`, and invalid `__iter__` results. Run:

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/iter_next.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/custom_iterator.ms"
```

Expected: missing protocol dispatch and missing `iter`/`next` registrations fail.

- [x] **Step 2: Implement native and instance protocol dispatch**

For instances, call `msMagicCall(L, obj, MS_MAGIC_ITER, 0, NULL, &result)` and accept only native iterators or instances with `MS_MAGIC_NEXT`. Advance instances with `MS_MAGIC_NEXT`; if it fails and `msExceptionIsA(L, L->error, msExceptionTypeOf(L, MS_EXC_STOP_ITERATION))` is true, call `msStateClearError`, set `hasValue=false`, and return `MS_OK`. Propagate every other error unchanged.

Register one rooted native C function for iterator `__next__`, following the existing container-method lookup pattern. Its receiver must be `MS_TYPE_ITERATOR`; it calls `msIterNext`, returns the value, or raises StopIteration on clean exhaustion.

- [x] **Step 3: Register iter/next with exact arity and exhaustion behavior**

```c
static struct MsObject* msBuiltinIter(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "iter", argc, 1, 1)) {
    return NULL;
  }
  struct MsObject* iterator = NULL;
  return msIterGetIter(L, argv[0], &iterator) == MS_OK ? iterator : NULL;
}
```

Implement `next` with argc 1–2. Root the iterator across protocol calls, return default only on `hasValue=false`, and otherwise call `msVmRaiseFmt(L, &L->main, MS_EXC_STOP_ITERATION, "iterator exhausted")`. Add both entries to `msBuiltinTable`.

- [x] **Step 4: Run protocol scripts and regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/iter_next.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/custom_iterator.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/stop_iteration.ms"
```

Expected: direct protocol scripts pass; for-in custom scripts still fail until Task 5.

- [x] **Step 5: Commit protocol dispatch**

```bash
git add src/object/ms_iterator.c src/object/ms_class.c src/vm/ms_state_internal.h src/gc/ms_gc.c src/vm/ms_builtin.c tests/c/test_object.c
git commit -m "✨ feat(iterator): dispatch native and instance protocols"
```

### Task 4: VM iteration instructions and generic unpacking

**Files:**
- Modify: `src/vm/ms_opcode.c`, `src/vm/ms_opcode.h`, `src/vm/ms_vm.c`
- Test: `tests/c/test_opcode.c`, `tests/c/test_vm.c`, `tests/ms/iteration/for_unpack.ms`

- [x] **Step 1: Add failing opcode and VM tests**

Assert `MS_OP_POP` has ABC metadata, GET_ITER replaces one value, ITER_NEXT success preserves the iterator and pushes a value, exhaustion pops and jumps, and UNPACK accepts list/str/range/custom instances. Include exact-length, too-few, too-many, and starred cases. Run:

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/for_unpack.ms"
```

Expected: opcode is absent, GET_ITER/ITER_NEXT are unimplemented, and generic unpacking fails.

- [x] **Step 2: Add POP and native opcode dispatch**

Append `MS_OP_POP` immediately after `MS_OP_UNPACK`, add its metadata, and implement `A` pops with evaluation-base underflow checks. GET_ITER replaces stack top after rooting the source and resulting iterator. ITER_NEXT roots the iterator across nested calls, refreshes `frame` after calls, pushes a produced value, or pops the iterator and applies `pc += msOpDecodeSAx(instr)` on exhaustion.

- [x] **Step 3: Generalize UNPACK while preserving Bx star semantics**

Root the source iterator, replace the source slot with the first produced value as values arrive, and keep every produced value on the evaluation stack. With `Bx == MS_UNPACK_NO_STAR`, fetch exactly A values and require one additional fetch to exhaust. With a star index, require at least A-1 values, collect the middle remainder into a rooted list, and retain the final A-stack-slot layout. Clean up to the original source slot on every error and propagate the original exception.

- [x] **Step 4: Run bytecode, unpack, and full C regressions**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/for_unpack.ms"
python run_tests.py --mslang build/mslang.exe --filter "variables/*.ms"
```

Expected: all CTests and generic/star unpack fixtures pass.

- [x] **Step 5: Commit VM iteration support**

```bash
git add src/vm/ms_opcode.c src/vm/ms_opcode.h src/vm/ms_vm.c tests/c/test_opcode.c tests/c/test_vm.c tests/ms/iteration/for_unpack.ms
git commit -m "✨ feat(vm): execute iteration and generic unpack opcodes"
```

### Task 5: Compile for-in with scoped per-iteration bindings

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/iteration/for_list.ms`, `for_dict.ms`, `for_str.ms`, `for_scope.ms`, `for_unpack.ms`

- [x] **Step 1: Add failing bytecode assertions and run them**

Assert iterable emission precedes the target scope, GET_ITER/ITER_NEXT order, UNPACK for multiple targets, continue patching, POP on break, and CLOSE_UPVALS on captured targets. Run:

```bash
cmake --build build
ctest --test-dir build -R test_compiler --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/for_*.ms"
```

Expected: current E307 for-in rejection causes the failures.

- [x] **Step 2: Compile the basic loop template**

Add `msCompilerCompileForIn` and route `MS_FOR_IN` to it. Compile iterable and GET_ITER before `msCompilerPushScope`; declare each target with `msCompilerDeclareLocal`; emit ITER_NEXT with a placeholder, direct store or UNPACK/store sequence, body, continue target, back edge, break-only POP, and shared exhaustion target. Keep `fn->stackDepth` at `baseDepth + 1` inside the loop and `baseDepth` after every exit.

- [x] **Step 3: Close captured targets once per iteration**

Record the for-in implicit scope depth in the existing loop context. Before the back edge, emit CLOSE_UPVALS for the target scope when `msScopeCapturedBaseAtDepth` reports captures. Ensure continue reaches this close, while break and normal scope exit do not close the same open upvalue twice. Preserve existing finally completion routing and stack-depth assertions.

- [x] **Step 4: Run all for-in and control-flow tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/for_*.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/custom_iterator.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/stop_iteration.ms"
python run_tests.py --mslang build/mslang.exe --filter "control_flow/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "closures/*.ms"
```

Expected: all for-in, custom-instance, StopIteration, and existing control-flow/closure fixtures pass.

- [x] **Step 5: Commit for-in compilation**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c tests/ms/iteration
git commit -m "✨ feat(compiler): compile scoped for-in loops"
```

### Task 6: Lazy range script behavior

**Files:**
- Modify: `src/vm/ms_builtin.c`, `src/vm/ms_vm.c`, `src/object/ms_iterator.c`
- Test: `tests/ms/iteration/range.ms`, `tests/ms/builtin/range.ms`, `tests/c/test_vm.c`

- [x] **Step 1: Run range fixtures and add boundary C tests**

```bash
python run_tests.py --mslang build/mslang.exe --filter "iteration/range.ms"
python run_tests.py --mslang build/mslang.exe --filter "builtin/range.ms"
```

Add C cases for negative index normalization, out-of-range IndexError, non-int index TypeError, mutation TypeError, and extreme one-element ranges. Expected: script failures show the old list implementation or missing range behavior; new C cases fail before range VM wiring.

- [x] **Step 2: Replace materialization and wire range operations**

Keep the existing argument parsing and zero-step/length checks, but return `msRangeNew(L, start, stop, step)`. Add `MS_TYPE_RANGE` to `len`; add range handling before the generic list-target rejection in INDEX/SET_INDEX/DEL_INDEX. Normalize negative indexes against `msRangeLen`, compute `start + index * step` without signed overflow, return `msNewInt`, and raise IndexError for invalid indexes. Reject writes/deletes with a range-specific TypeError.

- [x] **Step 3: Run range and container regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(vm|object)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/range.ms"
python run_tests.py --mslang build/mslang.exe --filter "builtin/range.ms"
python run_tests.py --mslang build/mslang.exe --filter "containers/*.ms"
```

Expected: all range and existing container tests pass; `type(range(3))` prints `<type 'range'>` when inspected with `str(type(...))`.

- [x] **Step 4: Commit lazy range behavior**

```bash
git add src/vm/ms_builtin.c src/vm/ms_vm.c src/object/ms_iterator.c tests/c/test_vm.c tests/ms/iteration/range.ms tests/ms/builtin/range.ms
git commit -m "♻️ refactor(iteration): make range lazy and indexable"
```

### Task 7: Lazy adapters, sorted, and reversed

**Files:**
- Modify: `src/object/ms_iterator.c`, `src/vm/ms_builtin.c`
- Test: `tests/ms/iteration/enumerate_zip.ms`, `map_filter.ms`, `sorted_reversed.ms`, `tests/c/test_gc.c`

- [x] **Step 1: Run composite-builtin fixtures red and add GC stress**

```bash
python run_tests.py --mslang build/mslang.exe --filter "iteration/enumerate_zip.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/map_filter.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/sorted_reversed.ms"
```

Add a C GC case that retains enumerate/zip/map/filter iterators, collects, and advances them. Expected: missing builtins and adapter kinds fail.

- [x] **Step 2: Implement enumerate/zip/map/filter/reversed construction and advancement**

Build and root inner iterators at construction. Produce freshly allocated list pairs/rows; keep inner values and rows rooted across allocations. Map calls its function with one positional argument through `msVmCallObject`; filter loops until a truthy result or exhaustion, using `msObjectTruthy` for predicate results. Reversed list uses decreasing indexes, reversed str scans UTF-8 boundaries without invalid decoding, and reversed range computes from `msRangeLen`.

Allow zero zip arguments by storing an empty inner list and immediately exhausting. Validate all supplied iterables eagerly, map/filter callability eagerly, enumerate start as int, and reversed source tags before allocation.

- [x] **Step 3: Implement stable sorted with key and reverse**

Collect through `msIterGetIter`/`msIterNext` into a rooted list. For keyed input, build rooted `[key, value, sequence]` decorations; for unkeyed input, compare values directly. Use an iterative bottom-up merge sort with an auxiliary array allocated by `msAlloc`/`msRealloc` and freed on every exit. Compare with `msObjectCompare`; reverse swaps the less-than direction while merge still chooses the left run on equality, preserving stability. Return a new list and never mutate the input.

Register `enumerate`, `zip`, `map`, `filter`, `sorted`, and `reversed` in `msBuiltinTable`; parse positional and existing keyword calling conventions for `start`, `key`, and `reverse`, rejecting duplicates and unknown names.

- [x] **Step 4: Run composite and GC tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(gc|object|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "iteration/enumerate_zip.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/map_filter.ms"
python run_tests.py --mslang build/mslang.exe --filter "iteration/sorted_reversed.ms"
```

Expected: all composite, stability, laziness, and GC tests pass.

- [x] **Step 5: Commit iteration builtins**

```bash
git add src/object/ms_iterator.c src/vm/ms_builtin.c tests/c/test_gc.c tests/ms/iteration/enumerate_zip.ms tests/ms/iteration/map_filter.ms tests/ms/iteration/sorted_reversed.ms
git commit -m "✨ feat(builtin): add lazy iteration adapters and sorting"
```

### Task 8: Review, complete verification, and task records

**Files:**
- Modify: any files needed for confirmed review findings
- Modify: `docs/tasks/26-iteration-protocol.md`, `docs/tasks/README.md`, this plan

- [x] **Step 1: Run independent spec, quality, and regression review**

Review the complete diff against every acceptance item, concentrating on root restoration after nested calls, StopIteration boundaries, stack depth on break/finally, per-iteration captures, signed overflow, keyword handling, stable reverse sorting, and error-path auxiliary-buffer cleanup. Add a failing regression for each confirmed defect before fixing it; do not make behavior-neutral unrelated changes.

- [x] **Step 2: Run the complete Debug verification**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
python tools/check_build_artifacts.py .
git diff --check
```

Expected: build, all CTests, all scripts, artifact check, and whitespace check pass. Compile each changed public-internal header standalone with MSVC `/W4 /WX`, writing objects and PDB only below `build/`.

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

Expected: each configuration builds and passes the same CTest/script totals. Record exact results in this plan. Do not claim Linux, macOS, or sanitizer coverage that was not run.

- [x] **Step 4: Update task records and plan evidence**

Change task 26 status to `✅` in the task file and index. Check only acceptance items actually verified; leave cross-platform items explicitly unchecked with a Windows-only verification note. Mark executed plan steps `[x]`, record commits and any code-level deviations beside affected steps, and preserve the documented `zip()` design decision.

- [x] **Step 5: Commit verified implementation records**

```bash
git add docs/tasks/26-iteration-protocol.md docs/tasks/README.md docs/superpowers/plans/2026-12-01-task-26-iteration-protocol.md
git commit -m "📝 docs(iteration): complete task 26"
```

- [x] **Step 6: Merge and clean up after a final clean-status check**

From the main worktree, confirm no uncommitted user changes, merge `task-26-iteration-protocol` with a concise conventional merge commit, remove the task worktree, and delete the local development branch:

```bash
git status --short --branch
git merge --no-ff task-26-iteration-protocol -m "🔧 chore(iteration): merge task 26"
git worktree remove .worktrees/task-26-iteration-protocol
git branch -d task-26-iteration-protocol
```

Expected: `main` contains the verified task, the development branch and worktree are gone, and both worktrees have no task-generated uncommitted files. Run the standard Debug CTest and script suite once on merged `main` before reporting completion.
