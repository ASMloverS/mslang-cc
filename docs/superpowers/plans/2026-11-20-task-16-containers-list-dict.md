# Task 16 Containers List and Dict Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver complete list and hash dict behavior with ordinary insertion/overwrite ordering and a documented tombstone-reuse exception, including C APIs, indexing, mutation, membership, methods, recursive equality, and numeric key unification.

**Architecture:** Extend the existing list dynamic array and replace the dict linear array with dense entries plus sparse indices. Compile existing index AST nodes to container opcodes, dispatch those opcodes in the VM, and expose cached C method objects through the existing attribute protocol.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3 script driver, mslang script tests.

**Design:** `docs/superpowers/specs/2026-11-20-task-16-containers-list-dict-design.md`

**Worktree:** `.worktrees/task-16-containers-list-dict`; branch `task-16-containers-list-dict`.

---

## File map

- Modify `src/object/ms_list.{h,c}`: list storage operations, methods, equality, and public wrappers.
- Modify `src/object/ms_dict.{h,c}`: ordered hash storage, methods, equality, and public wrappers.
- Modify `src/object/ms_object.{h,c}`: numeric equality/hash contracts and error-aware hashing.
- Modify `src/object/ms_class.c`: dispatch builtin container attributes and methods.
- Modify `src/vm/ms_state_internal.h`: cache list/dict C method objects.
- Modify `src/compiler/ms_compiler.c`: emit index read/write/augmented-write/delete instructions.
- Modify `src/vm/ms_vm.c`, `src/vm/ms_function.c`, `src/vm/ms_builtin.c`: execute container operations and use renamed internal mutation APIs.
- Create `include/mslang/container.h`: public container C API declarations.
- Modify `tests/c/test_object.c`, `tests/c/test_vm.c`: storage, numeric hash, OOM, malformed opcode, and allocation-balance coverage.
- Create `tests/ms/containers/`: every positive and negative fixture listed in task 16.
- Modify `docs/tasks/16-containers-list-dict.md`, `docs/tasks/README.md`, and this plan: record actual completion and verification.

Run commands from the Worktree root. Keep Debug output in `build/` and Release output in `build/release/`. Do not claim ASAN, Linux, or macOS verification on this host.

## Actual implementation and verification notes

- Dict probing is linear: `slot = (slot + 1) & mask`. Power-of-two table sizes and unit stride guarantee a full probe cycle; lookup and rebuild bound probing by the table size.
- Ordinary new keys append to the dense array and overwrites retain their positions. Insertion after deletion may reuse the first tombstone's dense slot, so reinserting a key can restore its former position instead of moving it to the end. This is an intentional ordering exception and known limitation, not a claim of Python-compatible reinsertion order. Snapshots, iteration, and compaction use current dense-slot order.
- Concrete-struct list/dict operations use the internal `...Value` names, including `msListGetValue`, `msListSetValue`, `msListAppendValue`, `msDictSetValue`, `msDictGetValue`, and `msDictContainsKey`; public opaque-object wrappers retain the C API names.
- Container C methods are created lazily and cached in `MsState.listMethods[4]` and `MsState.dictMethods[6]`, rather than registered in type-object method tables.
- Task 16 does not deliver list/dict GC child traversal. It releases container-owned storage only; marking list elements and live dict keys/values remains Task 17.
- Recursive equality and error-aware hashing use `msObjectValueEquals(MsState* L, ...)` and `msObjectHash(MsState* L, ..., uint32_t* out)`; the state parameter on value equality is intentional.
- `include/mslang/container.h` declares both constructors and all container operations. A public-signature compile check in `tests/c/test_object.c` failed before the constructor declarations were added and passed afterward.
- Final Windows x64 MSVC 14.38.33130 result: **137/137 scripts and 14/14 CTests in Debug**, and **137/137 scripts and 14/14 CTests in Release**. Debug uses `/RTC1`; ASAN, Linux, and macOS remain unverified.

### Task 1: List indexing, assignment, deletion, and public API

**Files:**
- Create: `include/mslang/container.h`, `tests/ms/containers/list_basic.ms`, `list_basic.out`, `list_index_oob.ms`, `.exit`
- Modify: `src/object/ms_list.{h,c}`, `src/object/ms_dict.{h,c}`, `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`, `src/vm/ms_function.c`, `src/vm/ms_builtin.c`
- Test: `tests/c/test_object.c`, `tests/c/test_compiler.c`

- [x] **Step 1: Write list fixtures and internal API assertions**

Create `list_basic.ms` covering `[]`, `[1, "two", 3.0]`, positive/negative reads and writes, deletion, `len`, truthiness, and augmented indexed assignment; print `list basic ok`. Add a separate out-of-range read/write/delete fixture with exit 1. Add C assertions for:

```c
int64_t normalized = 0;
MS_ASSERT_TRUE(msListNormalizeIndex(3, -1, &normalized));
MS_ASSERT_EQ(2, normalized);
MS_ASSERT_TRUE(!msListNormalizeIndex(3, -4, &normalized));
MS_ASSERT_EQ(MS_OK, msListAppendValue(L, list, value));
MS_ASSERT_TRUE(msListGetValue(L, list, -1) == value);
```

Add a compiler test expecting target, index, `MS_OP_INDEX` for `xs[-1]` and target, index, value, `MS_OP_SET_INDEX` for assignment.

- [x] **Step 2: Verify red**

Run:

```bash
cmake --build build
python run_tests.py --filter 'containers/list_*.ms'
./build/test_object.exe
./build/test_compiler.exe
```

Expected: list indexing is rejected or the new internal symbols/tests fail before implementation; existing literal tests remain green.

- [x] **Step 3: Implement list storage and index compilation**

Keep the existing layout and growth policy. Add these concrete internal interfaces:

```c
bool msListNormalizeIndex(int64_t len, int64_t index, int64_t* out);
struct MsObject* msListGetValue(MsState* L, struct MsList* list, int64_t index);
MsResult msListSetValue(MsState* L, struct MsList* list, int64_t index, struct MsObject* value);
MsResult msListAppendValue(MsState* L, struct MsList* list, struct MsObject* value);
MsResult msListDelete(MsState* L, struct MsList* list, int64_t index);
```

Rename existing internal dict insertion to `msDictSetValue` and update all current callers without changing its linear storage yet. In the compiler, compile `MS_AST_INDEX` with delta -1, single indexed assignment with delta -3, indexed augmented assignment through hidden target/index/value locals, and `del xs[i]` with delta -2. Remove the obsolete `variables/err_index_target` negative fixture.

- [x] **Step 4: Execute list opcodes and expose wrappers**

Add VM handlers for `INDEX`, `SET_INDEX`, `DEL_INDEX`, and `APPEND`. Validate stack shapes and integer list indices before mutation; leave operands on the stack on errors. Add `container.h` declarations and public wrappers that validate opaque object tags:

```c
int64_t msLen(MsState* L, MsObject* container);
MsObject* msListGet(MsState* L, MsObject* list, int64_t index);
void msListSet(MsState* L, MsObject* list, int64_t index, MsObject* value);
void msListAppend(MsState* L, MsObject* list, MsObject* value);
```

- [x] **Step 5: Verify green and commit**

Run the four commands from Step 2 plus `ctest --test-dir build --output-on-failure`. Commit with `✨ feat(list): add indexing and mutation`.

### Task 2: List methods and membership

**Files:**
- Create: `tests/ms/containers/list_methods.ms`, `.out`, `membership.ms`, `.out`, `list_pop_empty.ms`, `.exit`, `list_remove_missing.ms`, `.exit`, `list_method_type_error.ms`, `.exit`
- Modify: `src/object/ms_list.{h,c}`, `src/object/ms_class.c`, `src/vm/ms_state_internal.h`, `src/vm/ms_vm.c`

- [x] **Step 1: Write fixtures and verify red**

Cover 100 appends, insert at front/negative/clamped positions, pop, first-occurrence remove, negative deletion, nested values, `in`/`not in`, extracted bound methods, `hasattr`, and independent empty-pop, missing-remove, arity/type negatives. Run `python run_tests.py --filter 'containers/*.ms'`; expect missing attributes or unsupported `IN` before implementation.

- [x] **Step 2: Implement operations and cached methods**

Add:

```c
MsResult msListInsert(MsState* L, struct MsList* list, int64_t index, struct MsObject* value);
struct MsObject* msListPop(MsState* L, struct MsList* list);
bool msListRemove(MsState* L, struct MsList* list, struct MsObject* value);
bool msListContains(MsState* L, struct MsList* list, struct MsObject* value);
struct MsObject* msListMethod(MsState* L, struct MsString* name, bool create);
```

Use static append/insert/pop/remove descriptors and `L->listMethods[4]` for lazy C-function caching. Each method receives `argv[0]` as self, validates exact arity, and returns nil or the requested value. Extend class attribute lookup and `msObjLoadMethod` so list methods bind their receiver. Add list `MS_OP_IN` using `msListContains`.

- [x] **Step 3: Verify green and commit**

Run container scripts and the full CTest suite. Commit with `✨ feat(list): add methods and membership`.

### Task 3: Ordered hash dict and VM semantics

**Files:**
- Create: `tests/ms/containers/dict_basic.ms`, `.out`, `dict_key_missing.ms`, `.exit`, `dict_unhashable_key.ms`, `.exit`
- Modify: `src/object/ms_dict.{h,c}`, `src/object/ms_object.{h,c}`, `src/object/ms_class.c`, `src/vm/ms_vm.c`, `src/vm/ms_function.c`
- Test: `tests/c/test_object.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write dict fixtures and storage assertions**

Cover empty and mixed-key literals, reads/writes, replacement, delete, length, truthiness, missing-key errors, list keys, and `1/1.0/true` unification. Add C tests that insert enough string keys to grow beyond eight slots, delete to create tombstones, reinsert and assert reuse of the original dense slot, iterate live entries in current dense order, and assert allocation balance after close.

- [x] **Step 2: Verify red**

Run dict filters and `./build/test_object.exe`; expect missing dict indexing, debug hash assertions, or failed new storage assertions. Do not implement against a passing test.

- [x] **Step 3: Implement error-aware hashing and ordered storage**

Change the internal hash entry point to:

```c
bool msObjectHash(MsState* L, const struct MsObject* obj, uint32_t* out);
```

Update all callers. Unify bool/int/float equality and hashes, and report `unhashable type: '<name>'` for unsupported tags. Use this dict layout and core API:

```c
struct MsDictEntry {
  struct MsObject* key;
  struct MsObject* value;
  uint32_t hash;
};

struct MsDict {
  struct MsObjectHeader header;
  struct MsDictEntry* entries;
  int64_t entriesLen;
  int64_t used;
  int64_t fill;
  int32_t* indices;
  int64_t mask;
};

MsResult msDictSetValue(MsState* L, struct MsDict* dict, struct MsObject* key, struct MsObject* value);
struct MsObject* msDictGetValue(MsState* L, struct MsDict* dict, struct MsObject* key);
bool msDictContainsKey(MsState* L, struct MsDict* dict, struct MsObject* key);
MsResult msDictDeleteKey(MsState* L, struct MsDict* dict, struct MsObject* key);
```

Use 8 initial slots, cached-hash probing, two-thirds growth, tombstone reuse, compacting rehash, and allocation-failure rollback. Ordinary insertion appends and overwrite preserves position; deletion followed by reinsertion may reuse the original dense slot as an intentional exception to append ordering, without claiming Python-compatible reinsertion order. Remove the old special allocation in keyword binding and call the same insertion path. Keep `msDictNext` cursor based, skip tombstones, and traverse current dense order.

- [x] **Step 4: Execute dict opcodes and expose wrappers**

Add dict branches to index/set/delete/in. VM missing-key reads report `KeyError`; C `msDictGet` returns nil for a missing key. Add public wrappers:

```c
MsObject* msDictGet(MsState* L, MsObject* dict, MsObject* key);
void msDictSet(MsState* L, MsObject* dict, MsObject* key, MsObject* value);
bool msDictContains(MsState* L, MsObject* dict, MsObject* key);
void msDictDelete(MsState* L, MsObject* dict, MsObject* key);
```

- [x] **Step 5: Verify green and commit**

Run dict/membership scripts, object/VM C tests, and all CTests. Commit with `✨ feat(dict): add ordered hash storage`.

### Task 4: Dict methods and snapshots

**Files:**
- Create: `tests/ms/containers/dict_methods.ms`, `.out`, `dict_order.ms`, `.out`, `dict_method_type_error.ms`, `.exit`
- Modify: `src/object/ms_dict.{h,c}`, `src/object/ms_class.c`, `src/vm/ms_state_internal.h`

- [x] **Step 1: Write fixtures and verify red**

Cover `get` with and without defaults, `pop` hit/miss/default, `keys/values/items` snapshots, update append/overwrite, two-element item indexing, ordinary replacement order, deletion/reinsertion tombstone-slot reuse, and compaction preserving current dense order. Snapshots use current dense order rather than claiming Python-compatible reinsertion order. Also cover extracted methods and bad arity/update types. Run the three filters and confirm missing-method failures.

- [x] **Step 2: Implement dict operations and methods**

Add:

```c
struct MsObject* msDictPop(MsState* L, struct MsDict* dict, struct MsObject* key);
MsResult msDictUpdate(MsState* L, struct MsDict* dst, struct MsDict* src);
struct MsObject* msDictMethod(MsState* L, struct MsString* name, bool create);
```

Implement six C functions using `L->dictMethods[6]`. Build snapshots in `msDictNext` order; root each result list and each item pair across allocations. `pop` without a default propagates missing-key errors, while the default form returns the supplied object. `update` requires a dict receiver argument.

- [x] **Step 3: Verify green and commit**

Run all container scripts and full CTests. Commit with `✨ feat(dict): add methods and snapshots`.

### Task 5: Recursive equality and hardening

**Files:**
- Create: `tests/ms/containers/equality.ms`, `.out`
- Modify: `src/object/ms_list.{h,c}`, `src/object/ms_dict.{h,c}`, `src/object/ms_object.c`
- Test: `tests/c/test_object.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write equality and OOM regressions**

Cover nested list/dict equality, length/value differences, order-independent dict equality, cross-type inequality, unchanged operands, and self-identity. Add C tests for list insert/remove and dict growth/allocation failures, malformed container opcode stack underflow, invalid indices, unhashable keys, and zero live blocks after close. Run them and record expected failures before changing production code.

- [x] **Step 2: Implement value dispatch and fix demonstrated defects**

Add:

```c
bool msListEqual(MsState* L, struct MsList* a, struct MsList* b);
bool msDictEqual(MsState* L, struct MsDict* a, struct MsDict* b);
```

Dispatch list/dict from `msObjectValueEquals`, retaining identity and NaN behavior. Dict equality compares live key sets and corresponding values without considering insertion order. Make only cleanup/stack corrections exposed by the new tests.

- [x] **Step 3: Verify green and commit**

Run all scripts and CTests. Commit with `🐛 fix(containers): complete equality and cleanup`.

### Task 6: Documentation and final verification

**Files:**
- Modify: `docs/tasks/16-containers-list-dict.md`, `docs/tasks/README.md`, this plan

- [x] **Step 1: Align documentation**

Mark only locally demonstrated acceptance items complete, record Windows MSVC Debug/Release results without ASAN/Linux/macOS claims, update the task index to ✅, and check the plan steps with actual test counts and implementation deviations.

- [x] **Step 2: Run complete Debug verification**

```bash
cmake --build build
python run_tests.py
ctest --test-dir build --output-on-failure
python tools/check_build_artifacts.py .
git diff --check
```

Expected: all discovered scripts and all 14 CTests pass; artifact and whitespace checks are clean.

- [x] **Step 3: Run complete Release verification**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
python run_tests.py --mslang build/release/mslang.exe
ctest --test-dir build/release --output-on-failure
python tools/check_build_artifacts.py .
```

Expected: the same script and CTest counts pass in Release.

- [x] **Step 4: Review and commit the verified change set**

Inspect status, full diff, `git diff --check main...HEAD`, C API declarations, direct allocation calls, root cleanup, and scope exclusions. Commit documentation with `📝 docs(containers): complete task 16`.

- [ ] **Step 5: Merge after clean verification**

From the primary checkout run `git merge --no-ff task-16-containers-list-dict -m '🔧 chore(containers): merge task 16'`. Run full Debug scripts/CTest/artifact checks on main, then remove the Worktree and delete the task branch; confirm clean status and remaining branches.
