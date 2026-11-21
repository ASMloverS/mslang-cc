# Task 17 GC Mark-Sweep Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver a single-threaded STW mark-sweep collector that reclaims unreachable object graphs while preserving every VM, global, cache, error, and explicit C root.

**Architecture:** Embed `MsGc` in `MsState`, move the all-objects list and allocation counters into it, and route the existing object allocation funnel through `msGcAlloc`. Use an explicit non-recursive mark stack and type-directed child traversal; keep manually owned `Proto` objects outside the sweep list while traversing their constants.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, `ms_test.h`, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-21-task-17-gc-mark-sweep-design.md`

**Worktree:** `.worktrees/task-17-gc-mark-sweep`; branch `task-17-gc-mark-sweep`.

---

## File map

- Create `src/gc/ms_gc.{h,c}`: GC state, roots, marking, sweeping, triggers, and statistics.
- Modify `src/object/ms_object.{h,c}`: allocation funnel, type-directed traversal/free/size, and heap-to-state binding.
- Modify `src/object/ms_list.c`, `ms_dict.c`: auxiliary allocation accounting.
- Modify `src/vm/ms_state_internal.h`, `ms_state.c`, `ms_vm.{h,c}`, `ms_eval.c`: state lifecycle, root scanning inputs, root wrappers, and compiler-to-runtime protection.
- Modify `src/vm/ms_function.c`, `ms_proto.{h,c}` only where traversal or Proto ownership comments require alignment.
- Modify `CMakeLists.txt`: build the GC module and register `test_gc`.
- Create `tests/c/test_gc.c`: algorithm, roots, OOM, and lifecycle tests.
- Create `tests/ms/gc/`: four allocation-pressure fixtures and `.out` files.
- Modify `docs/tasks/17-gc-mark-sweep.md`, `docs/tasks/README.md`, and this plan: record delivered behavior and verified results.

Run commands from the Worktree root. Debug output stays in `build/`; Release output stays in `build/release/`. Do not claim ASAN, Linux, or macOS verification on this host.

## Actual implementation and verification notes

- `MsHeap` stores its owning `MsState`, while `MsState.gc` owns the all-objects list, object/byte counters, mark stack, and explicit root stack. Existing concrete allocation call sites remain unchanged.
- `Proto` objects remain outside the sweep list and use reference counting across parent pools, functions, and evaluations. Per-generation mark-stack deduplication traverses nested constant trees without recursion or repeated work.
- Compilation disables automatic GC in a nested critical section. A successful Proto is rooted before GC is re-enabled; failure paths free unrooted Proto storage before re-enabling.
- Active call frames retain their function owner so frame upvalue arrays cannot dangle. Open upvalue lists own one reference until close, allowing unreachable closures to be collected safely.
- Review regressions cover rooted `range(50000)`, functions and Proto graphs shared across evaluations, external varargs binding under forced GC, composite class/container/callable graphs, and mid-traversal OOM.
- Final local result: **17 GC unit tests, 15/15 CTests, and 142/142 scripts in both Windows MSVC Debug and Release**. Debug uses `/RTC1`; ASAN, Linux, and macOS remain unverified.

### Task 1: GC lifecycle and allocation ownership

**Files:**
- Create: `src/gc/ms_gc.h`, `src/gc/ms_gc.c`, `tests/c/test_gc.c`
- Modify: `CMakeLists.txt`, `src/object/ms_object.{h,c}`, `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`
- Test: `tests/c/test_gc.c`, `tests/c/test_object.c`, `tests/c/test_string.c`, `tests/c/test_proto.c`, `tests/c/test_compiler.c`

- [ ] **Step 1: Write failing lifecycle and registration tests**

Add `test_gc.c` to the build before implementing the module. The first tests create a full state, assert the default threshold and empty mark/root stacks, allocate two uncached integers, and inspect the list and statistics:

```c
MS_TEST(gc, initAndRegisterObjects) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  struct MsGcStats before;
  msGcGetStats(L, &before);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, before.thresholdBytes);
  MS_ASSERT_EQ(0, before.collectCount);
  struct MsObject* first = msNewInt(L, 5000);
  struct MsObject* second = msNewInt(L, 5001);
  MS_ASSERT_TRUE(first != NULL && second != NULL);
  MS_ASSERT_TRUE(L->gc.allObjects == second);
  MS_ASSERT_TRUE(second->header.gcNext == first);
  MS_ASSERT_EQ(MS_GC_WHITE, first->header.markColor);
  struct MsGcStats after;
  msGcGetStats(L, &after);
  MS_ASSERT_EQ(before.objectCount + 2, after.objectCount);
  MS_ASSERT_EQ(before.allocBytes + 2 * sizeof(struct MsInt), after.allocBytes);
  msCloseState(L);
}
```

Adapt existing heap tests to bind a state and inspect `state.gc.allObjects/objectCount` rather than `heap.allObjects/objectCount`. Keep assertions for LIFO links, OOM rollback, static objects, and zero live allocation blocks.

- [ ] **Step 2: Verify the new tests are red**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
```

Expected: compilation fails because `gc/ms_gc.h`, `MsState.gc`, `msGcGetStats`, or `MS_GC_DEFAULT_THRESHOLD_BYTES` is absent. Do not implement against a passing test.

- [ ] **Step 3: Implement state, list, and allocation migration**

Define the public-internal interface with these exact core types and constants:

```c
typedef enum {
  MS_GC_WHITE = 0,
  MS_GC_BLACK = 1
} MsGcColor;

#define MS_GC_DEFAULT_THRESHOLD_BYTES (1024u * 1024u)
#define MS_GC_MIN_THRESHOLD_BYTES MS_GC_DEFAULT_THRESHOLD_BYTES
#define MS_GC_GROW_PERCENT 100
#define MS_GC_MARK_STEP_BUDGET 256

struct MsGc {
  struct MsObject* allObjects;
  struct MsObject** markStack;
  size_t markStackCount;
  size_t markStackCapacity;
  struct MsObject** roots;
  size_t rootCount;
  size_t rootCapacity;
  size_t objectCount;
  size_t allocBytes;
  size_t thresholdBytes;
  size_t lastLiveBytes;
  int disableCount;
  uint64_t collectCount;
};
```

Initialize `L->gc` before `L->heap`. Change `msHeapInit(MsState* L, struct MsHeap* heap)` to store the owner and keep the existing concrete `msObjectAlloc(heap, ...)` signature. In `msObjectAlloc`, allocate and initialize the raw header, call `msGcAlloc(heap->state, obj, size)`, and free the raw object if registration fails. Implement `msGcInit`, `msGcDestroy`, `msGcAlloc`, `msGcAccountAlloc`, and `msGcGetStats`; leave collection as an `MS_OK` no-op until Task 3.

Split object destruction into `msObjFree(MsState* L, struct MsObject* obj)` for payload/intern/body release and an unlinking `msObjectFree` wrapper. Implement `msGcFreeAllObjects` as a linear walk and make `msCloseState` destroy coroutine storage, free all GC objects, destroy GC arrays, then release heap buckets and the state.

- [ ] **Step 4: Verify lifecycle tests and old object tests are green**

Run:

```bash
cmake --build build
./build/test_gc.exe
./build/test_object.exe
./build/test_string.exe
./build/test_proto.exe
./build/test_compiler.exe
```

Expected: all listed binaries exit 0; allocation-balance assertions report zero live blocks after close.

- [ ] **Step 5: Commit the ownership migration**

```bash
git add CMakeLists.txt src/gc src/object/ms_object.* src/vm/ms_state* tests/c
git commit -m "✨ feat(gc): add allocation registry and lifecycle"
```

### Task 2: Non-recursive object graph marking

**Files:**
- Modify: `src/gc/ms_gc.{h,c}`, `src/object/ms_object.{h,c}`, `src/vm/ms_proto.h`
- Test: `tests/c/test_gc.c`

- [ ] **Step 1: Write failing graph and budget tests**

Construct a rooted outer list containing an inner list and a long, non-interned string. Push the outer object with `msGcMarkObject`, then call `msGcMarkStep(L, 1, &done)` repeatedly:

```c
MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
MS_ASSERT_EQ(MS_GC_BLACK, outer->header.markColor);
bool done = false;
MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
MS_ASSERT_TRUE(!done);
MS_ASSERT_EQ(MS_GC_BLACK, inner->header.markColor);
MS_ASSERT_EQ(MS_GC_WHITE, string->header.markColor);
MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
MS_ASSERT_TRUE(!done);
MS_ASSERT_EQ(MS_GC_BLACK, string->header.markColor);
MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
MS_ASSERT_TRUE(done);
MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, NULL));
```

Add fixtures for dict live entries versus tombstones, class/instance/name tables, bound methods, function defaults/upvalues, C function names, and Proto constants. Build a two-list cycle and assert a finite number of steps drains the stack.

- [ ] **Step 2: Verify graph tests are red**

Run `cmake --build build && ./build/test_gc.exe`.

Expected: link failure for `msGcMarkObject/msGcMarkStep`, or black-color/child-mark assertions fail. Record the observed failure before implementation.

- [ ] **Step 3: Implement mark stack and type-directed traversal**

Implement doubling growth with `SIZE_MAX` checks and rollback on OOM. Only color a white object after its stack slot is available. `msGcMarkStep` pops at most `budget` entries, calls `msObjTraverse`, propagates child OOM, and sets `*done` when the stack is empty.

Implement `msObjTraverse` as a switch over all existing tags. Mark list elements, live dict keys/values, class and instance name-table entries, bound-method fields, function defaults and upvalue values, and C function names. Static leaf types use an empty case; unsupported future tags also do nothing until their storage exists.

For `MS_TYPE_PROTO`, traverse `name`, `sourceFile`, `paramNames`, and `consts` without putting the Proto itself on the sweep list. Document in `ms_proto.h` that Proto remains manually owned and serves only as a graph traversal edge. `msObjSize` returns each concrete object allocation size, including string flexible-array bytes; manually owned Proto returns zero.

- [ ] **Step 4: Verify graph tests and regressions**

Run:

```bash
cmake --build build
./build/test_gc.exe
ctest --test-dir build --output-on-failure
```

Expected: graph, cycle, and budget tests pass; no existing CTest or script regresses.

- [ ] **Step 5: Commit marking**

```bash
git add src/gc src/object/ms_object.* src/vm/ms_proto.h tests/c/test_gc.c
git commit -m "✨ feat(gc): mark object graphs iteratively"
```

### Task 3: Complete roots, sweep, and adaptive collection

**Files:**
- Modify: `src/gc/ms_gc.{h,c}`, `src/vm/ms_vm.{h,c}`, `src/vm/ms_state_internal.h`, `src/object/ms_list.c`, `src/object/ms_dict.c`, `src/object/ms_class.c`
- Test: `tests/c/test_gc.c`, `tests/c/test_object.c`, `tests/c/test_vm.c`

- [ ] **Step 1: Write failing survival and reclamation tests**

Create one otherwise unreachable object per root category: global value, evaluation-stack slot, frame upvalue, explicit root, error slot, method cache, and interned string. After `msGcCollect`, assert each pointer still has valid contents. Create an unreferenced long string and two mutually referencing lists; assert collection reduces `objectCount` by exactly those unreachable nodes and updates `lastLiveBytes`, `allocBytes`, `collectCount`, and `thresholdBytes`.

Add an empty-state collection test and a saturated adaptive-threshold test:

```c
MS_ASSERT_EQ(MS_OK, msGcCollect(L));
MS_ASSERT_EQ(before.collectCount + 1, after.collectCount);
MS_ASSERT_EQ(0, after.allocBytes);
MS_ASSERT_TRUE(after.thresholdBytes >= MS_GC_MIN_THRESHOLD_BYTES);
MS_ASSERT_TRUE(after.thresholdBytes == MS_GC_MIN_THRESHOLD_BYTES
    || after.thresholdBytes == after.lastLiveBytes * 2);
```

- [ ] **Step 2: Verify collection tests are red**

Run `cmake --build build && ./build/test_gc.exe`.

Expected: `msGcCollect`, root scanning, or sweep symbols are missing, or unreachable objects remain registered.

- [ ] **Step 3: Implement roots and collection**

Implement `msGcMarkCoroutine` for active frames, Proto graphs, upvalue values, and `[0, stackTop)` evaluation slots. Add `scratchLen` to `MsCoroutine`, maintain it around argument binding, and scan its initialized slots. Scan globals, builtin types, explicit roots, errors, `initName`, method caches, intern buckets, and embedded singletons/caches in `msGcMarkRoots`.

Implement `msGcSweep` with a pointer-to-pointer walk. Free white nodes after unlinking, reset surviving nodes to white, accumulate live bytes, clear `allocBytes`, increment `collectCount`, and calculate `max(1 MiB, liveBytes * 2)` with overflow saturation. At the start of `msGcCollect`, reset linked colors and mark-stack depth so an earlier OOM cannot poison a retry.

- [ ] **Step 4: Migrate the explicit root stack**

Implement `msGcRootPush/msGcRootPop` with initial capacity 8, doubling growth, NULL placeholders, and an empty-pop assertion. Make the existing wrappers exact delegates:

```c
MsResult msVmRootPush(MsState* L, struct MsObject* value) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  return msGcRootPush(L, value);
}

void msVmRootPop(MsState* L) {
  msGcRootPop(L);
}
```

Update root-growth OOM tests to inspect `gc.rootCount/rootCapacity` and verify failed pushes restore the previous count. Keep dict snapshot and class-attribute root pairing unchanged at call sites.

- [ ] **Step 5: Verify full collection and regressions**

Run:

```bash
cmake --build build
./build/test_gc.exe
./build/test_object.exe
./build/test_vm.exe
python run_tests.py
```

Expected: all C tests and all scripts pass, including explicit-root OOM restoration.

- [ ] **Step 6: Commit collection**

```bash
git add src/gc src/object src/vm tests/c
git commit -m "✨ feat(gc): sweep unreachable objects"
```

### Task 4: Automatic triggers, OOM recovery, and compile safety

**Files:**
- Modify: `src/gc/ms_gc.{h,c}`, `src/object/ms_list.c`, `src/object/ms_dict.c`, `src/vm/ms_eval.c`, `src/vm/ms_vm.c`
- Test: `tests/c/test_gc.c`, `tests/c/test_vm.c`

- [ ] **Step 1: Write failing trigger and OOM tests**

Set `thresholdBytes` to the current `allocBytes` and allocate one uncached integer; assert `collectCount` increments. Nest disable twice, cross the threshold, and assert no collection until the second enable. Assert manual collection still runs while disabled.

Inject `msMemSetFailAfter(0)` immediately before a root-stack or mark-stack growth and assert `MS_ERROR_OOM`, unchanged original stack pointer/capacity, and no sweep. Retry with failure injection disabled and assert the same graph collects correctly. Account list growth and dict growth with `msGcAccountAlloc`; assert accounting alone never collects.

- [ ] **Step 2: Verify trigger tests are red**

Run `cmake --build build && ./build/test_gc.exe`.

Expected: automatic collection, deferred enable collection, or auxiliary accounting assertions fail.

- [ ] **Step 3: Implement trigger and recovery behavior**

Use `allocBytes >= thresholdBytes` at the single `msGcAlloc` trigger point. `msGcDisable` increments the nesting counter; `msGcEnable` decrements it with an underflow assertion and collects on the transition to zero when over threshold. Collection failures call `msStateSetOom` and return `MS_ERROR_OOM`; no sweep occurs after a marking failure.

Account only newly acquired auxiliary bytes after successful list/dict growth. Leave existing OOM-preserves-storage behavior intact. Root C callback arguments across callback execution by saving `rootCount`, pushing each non-NULL argument, and restoring the saved count on every exit.

- [ ] **Step 4: Protect compiler-owned graphs**

In `msEvalFile`, disable automatic GC before parser/compiler object creation. On successful compilation, push the returned Proto as an explicit traversal root before enabling GC. Keep that root through `msCallProto`, then pop it and call `msProtoFree`. On syntax/OOM exits, enable GC only after compiler-owned builders are destroyed and no unrooted local object is subsequently used.

The control flow must be equivalent to:

```c
msGcDisable(L);
result = compileAndDestroyBuilders();
if (result == MS_OK) {
  result = msGcRootPush(L, (struct MsObject*)proto);
}
msGcEnable(L);
if (result == MS_OK) {
  result = msCallProto(L, &L->main, proto, 0, NULL, &ignored);
}
if (rooted) {
  msGcRootPop(L);
}
msProtoFree(proto);
```

- [ ] **Step 5: Verify trigger tests and complete Debug suite**

Run:

```bash
cmake --build build
./build/test_gc.exe
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: all Debug checks pass and all script counts remain green.

- [ ] **Step 6: Commit triggers and compile safety**

```bash
git add src/gc src/object src/vm tests/c
git commit -m "✨ feat(gc): add adaptive collection triggers"
```

### Task 5: Script pressure tests, documentation, and final verification

**Files:**
- Create: `tests/ms/gc/alloc_pressure.ms`, `alloc_pressure.out`, `live_set.ms`, `live_set.out`, `cycles.ms`, `cycles.out`, `call_frames.ms`, `call_frames.out`
- Modify: `docs/tasks/17-gc-mark-sweep.md`, `docs/tasks/README.md`, `docs/superpowers/plans/2026-11-21-task-17-gc-mark-sweep.md`

- [ ] **Step 1: Add pressure fixtures and observe their pre-GC behavior**

Each fixture must allocate well over 1 MiB using long strings, uncached integers, or lists and print exactly one success line:

```ms
checksum := 0
for i := 0; i < 20000; i++ {
    values := [i, i + 1, i + 2]
    checksum = (checksum + values[0] + values[2]) % 1000000007
}
assert(checksum == 400020000)
print("gc alloc pressure ok")
```

Use independently calculated expected checksums for the final fixture. `live_set.ms` retains and validates every tenth long string while producing garbage; `cycles.ms` drops a two-list cycle before further pressure; `call_frames.ms` recursively retains list arguments and validates the returned sum. Add matching `.out` files with LF endings.

- [ ] **Step 2: Run focused scripts and C tests**

Run:

```bash
python run_tests.py --filter 'gc/*.ms'
./build/test_gc.exe
```

Expected: all four scripts print their exact success lines and exit 0. If a fixture exposes premature reclamation, return to the responsible root/traversal test before changing fixture expectations.

- [ ] **Step 3: Update completion documentation**

Mark only locally verified acceptance items complete in task 17 and the task index. Record that `Proto` remains manually owned but traversed, explicit roots no longer consume evaluation-stack slots, and auxiliary buffer accounting is approximate. Add actual Debug/Release test counts to this plan; leave cross-platform and ASAN items explicitly unverified.

- [ ] **Step 4: Run final Debug and Release verification**

Run:

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: Debug and Release builds have zero warnings/errors, every CTest and script passes, artifact checking passes, and the status contains only intended source/document changes.

- [ ] **Step 5: Commit tests and completion records**

```bash
git add tests/ms/gc docs/tasks docs/superpowers/plans/2026-11-21-task-17-gc-mark-sweep.md
git commit -m "✅ test(gc): add allocation pressure coverage"
```

- [ ] **Step 6: Review, merge, and clean up**

Use the requesting-code-review and verification-before-completion skills. Address in-scope findings, rerun affected tests, and inspect the complete diff. Merge the branch into `main` with `🔧 chore(gc): merge task 17`, rerun CTest and script tests on `main`, then delete the `task-17-gc-mark-sweep` branch and remove its Worktree. Confirm final `git status --short --branch`, `git branch --list`, and `git worktree list` show a clean `main` with no task branch or Worktree.
