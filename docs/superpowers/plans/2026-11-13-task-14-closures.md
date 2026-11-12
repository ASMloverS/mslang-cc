# Task 14 Closures Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver lexical closures with shared by-reference upvalues for nested functions and lambdas, including every frame exit, block exit, stack relocation, and error cleanup path.

**Architecture:** Add a refcounted non-GC `MsUpvalue` module with a per-coroutine descending open list. Compile capture descriptors into each child Proto, assemble function upvalues at MAKE time without stack passing, and close open values at explicit scope exits or implicit frame teardown.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3 script driver, mslang script tests.

**Design:** `docs/superpowers/specs/2026-11-13-task-14-closures-design.md`

**Worktree:** `.worktrees/task-14-closures`; branch `task-14-closures`.

---

## File map

- Create `src/vm/ms_upvalue.h` and `src/vm/ms_upvalue.c`: upvalue storage, open-list lookup/insertion, close, refcounting, and stack relocation.
- Modify `src/vm/ms_proto.h` and `src/vm/ms_proto.c`: own `MsUpvalueDesc` arrays and print capture metadata in Proto dumps.
- Modify `src/vm/ms_function.h` and `src/vm/ms_function.c`: attach and release function upvalue arrays.
- Modify `src/vm/ms_vm.h` and `src/vm/ms_vm.c`: coroutine open list, upvalue opcodes, MAKE assembly, frame teardown, error unwinding, and stack relocation.
- Modify `src/compiler/ms_compiler.c`: recursive lexical capture resolution, descriptor generation, upvalue loads/stores, and CLOSE emission for scope exits and jumps.
- Modify `src/compiler/ms_scope.h` and `src/compiler/ms_scope.c`: expose captured-slot queries for blocks being exited.
- Modify `CMakeLists.txt`: compile the new upvalue module.
- Modify `tests/c/test_proto.c` and `tests/c/test_compiler.c`: update existing metadata and outer-local expectations; do not create a new C test file.
- Create `tests/ms/closures/`: all task 14 positive scripts and the runtime-error companions.
- Remove `tests/ms/functions/err_outer_local.ms`, `.err`, and `.exit`: the old negative becomes positive closure coverage.
- Modify `docs/tasks/05-bytecode-proto.md`, `docs/tasks/13-functions-calls.md`, `docs/tasks/14-closures.md`, and `docs/tasks/README.md`: align metadata/MAKE semantics and record verified completion.
- Modify this plan: check completed steps and record verification evidence.

Run all commands from the worktree root. All build output stays under `build/`; use Debug in `build/` and Release in `build/release/`. Do not claim ASAN, Linux, or macOS verification on this Windows host.

### Task 1: Build basic shared and escaping closures

**Files:**
- Create: `tests/ms/closures/read_capture.ms`, `write_capture.ms`, `counter.ms`, `shared_capture.ms`
- Create: `src/vm/ms_upvalue.h`, `src/vm/ms_upvalue.c`
- Modify: `CMakeLists.txt`, `src/vm/ms_proto.h`, `src/vm/ms_proto.c`, `src/vm/ms_function.h`, `src/vm/ms_function.c`, `src/vm/ms_vm.h`, `src/vm/ms_vm.c`, `src/compiler/ms_compiler.c`
- Test: `tests/c/test_proto.c`, `tests/c/test_compiler.c`

- [ ] **Step 1: Configure the isolated build and establish a clean baseline**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: the existing 14 CTests and every pre-task-14 MS script pass. Record the script count in this plan before changing behavior.

- [ ] **Step 2: Write the basic closure fixtures**

Create `read_capture.ms`:

```ms
func makeReader() {
    value := 10
    func read() {
        return value
    }
    assert(read() == 10)
    value = 20
    assert(read() == 20)
    return read
}

reader := makeReader()
assert(reader() == 20)
print("read capture ok")
```

Create `write_capture.ms`, incorporating the old `err_outer_local.ms` scenario:

```ms
func outer() {
    value := 42
    func inner() {
        value += 1
        return value
    }
    assert(inner() == 43)
    assert(value == 43)
    value = 50
    assert(inner() == 51)
    assert(value == 51)
}

outer()
print("write capture ok")
```

Create `counter.ms`:

```ms
func makeCounter() {
    count := 0
    func increment() {
        count += 1
        return count
    }
    return increment
}

firstCounter := makeCounter()
secondCounter := makeCounter()
assert(firstCounter() == 1)
assert(firstCounter() == 2)
assert(secondCounter() == 1)
assert(firstCounter() == 3)
assert(secondCounter() == 2)
print("counter ok")
```

Create `shared_capture.ms`:

```ms
func makeAccessors() {
    value := 0
    func get() {
        return value
    }
    func set(nextValue) {
        value = nextValue
    }
    return get, set
}

getter, setter := makeAccessors()
assert(getter() == 0)
setter(7)
assert(getter() == 7)
setter(11)
assert(getter() == 11)
print("shared capture ok")
```

- [ ] **Step 3: Verify the basic fixtures are red**

Run:

```bash
python run_tests.py --filter 'closures/read_capture.ms'
python run_tests.py --filter 'closures/write_capture.ms'
python run_tests.py --filter 'closures/counter.ms'
python run_tests.py --filter 'closures/shared_capture.ms'
```

Expected: all four fail during compilation with `error E310: upvalue capture belongs to task 14`.

- [ ] **Step 4: Add upvalue structures, ownership, and Proto metadata**

Create `ms_upvalue.h` with guard `MSLANG_SRC_VM_MS_UPVALUE_H_`, self-contained `<stdint.h>` and `<mslang/state.h>` includes, and these declarations:

```c
struct MsCoroutine;

struct MsUpvalue {
  struct MsObject** location;
  struct MsObject* closed;
  struct MsUpvalue* next;
  int refcount;
};

struct MsUpvalueDesc {
  uint8_t inStack;
  uint16_t index;
};

struct MsUpvalue* msUpvalueCapture(MsState* L, struct MsCoroutine* co, struct MsObject** slot);
void msUpvalueClose(struct MsCoroutine* co, struct MsObject** level);
struct MsUpvalue* msUpvalueRef(struct MsUpvalue* uv);
void msUpvalueUnref(struct MsUpvalue* uv);
void msUpvalueFixStack(struct MsCoroutine* co, struct MsObject** oldStack);
```

Include `vm/ms_upvalue.h` from `ms_vm.h`, add `struct MsUpvalue* openUpvalues` to `MsCoroutine`, and add `struct MsUpvalueDesc* upvalueDescs` plus `int upvalueCount` to `MsProto`. Free the descriptor array in `msProtoReleaseContents`, shrink it in `msProtoBuild`, and dump entries as `inStack=<0|1> index=<n>`.

Implement the five upvalue functions in `ms_upvalue.c`. Capture searches the descending list, reuses an exact slot with a refcount increment, or allocates a `refcount=1` node before the first lower slot. Close unlinks all nodes whose location is at least `level`, copies `*location` into `closed`, redirects `location`, and clears `next`. Unref asserts `location == &closed` before the zero-ref free. FixStack adjusts every open node by `co->stack - oldStack`.

Add `src/vm/ms_upvalue.c` to the `mslang` target. Add this function-object API and release each slot before freeing the array:

```c
void msFunctionAttachUpvalues(struct MsFunction* fn, struct MsUpvalue** upvalues, int upvalueCount);
```

The attach helper asserts that the count equals `fn->proto->upvalueCount`, that nonzero counts have an array, and that the destination is empty. Extend existing Proto C assertions with:

```c
MS_ASSERT_TRUE(b.proto.upvalueDescs == NULL);
MS_ASSERT_EQ(0, b.proto.upvalueCount);
```

- [ ] **Step 5: Resolve direct outer locals and emit upvalue operations**

Add fixed-capacity descriptor storage to `MsFuncCtx`, using `MS_SCOPE_MAX_LOCALS` as the 256-entry limit:

```c
struct MsUpvalueDesc upvalues[MS_SCOPE_MAX_LOCALS];
int upvalueCount;
```

Implement direct-parent resolution in `msCompilerResolveName`: check current locals and explicit globals first; if a direct-parent local matches, set its `isCaptured`, add or reuse an `{inStack=1, index=parentSlot}` descriptor in the current function, and return `MS_RESOLVE_UPVALUE` with the child upvalue index. Names not found in the direct parent remain global in this task; recursive forwarding is Task 2.

Replace both E310 branches with:

```c
msCompilerEmitABC(c, MS_OP_LOAD_UPVAL, (uint8_t)slot, 0, 1);
msCompilerEmitABC(c, MS_OP_STORE_UPVAL, (uint8_t)slot, 0, -1);
```

Copy the completed descriptor array into `builder.proto.upvalueDescs` with `msAlloc` in `msCompilerPopFunc`, set `upvalueCount`, and leave cleanup to Proto ownership. Keep the MAKE stack delta at `1 - child->defaultCount`; no upvalue values are pushed.

Replace `Compiler.OuterLocalReportsE310` with a positive test that compiles the same source and asserts `MS_OK`, one child descriptor `{1, 0}`, and `LOAD_UPVAL` in the child. Update its test-table name accordingly.

- [ ] **Step 6: Execute upvalue opcodes and close returned frames**

Add `LOAD_UPVAL`, `STORE_UPVAL`, and `CLOSE_UPVALS` dispatch with index/stack validation matching LOCAL operations. LOAD pushes `*frame->upvalues[index]->location`; STORE pops into that location; CLOSE calls `msUpvalueClose(co, co->stack + frame->baseIndex + msOpDecodeA(instr))` after validating the local slot.

Extend MAKE handling to allocate `proto->upvalueCount` pointers, capture `{1,index}` from `co->stack + frame->baseIndex + index`, and reject `{0,index}` temporarily as invalid until Task 2. Attach the array immediately after `msNewFunction`; on any failure, unref already assembled entries, free the assembly and defaults arrays, and propagate OOM or the metadata error. Keep the new function in its stack slot before capture allocations.

Call `msUpvalueClose(co, co->stack + frame->baseIndex)` inside `msVmReturnValue` before changing `stackTop` or `frameCount`. Add the same close to `msCoroutineDestroy` for every live frame before freeing its stack. Preserve the existing function-to-frame upvalue borrowing already present in push and tail-call setup.

- [ ] **Step 7: Build and verify basic closures**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/read_capture.ms'
python run_tests.py --filter 'closures/write_capture.ms'
python run_tests.py --filter 'closures/counter.ms'
python run_tests.py --filter 'closures/shared_capture.ms'
ctest --test-dir build --output-on-failure
```

Expected: all four scripts print their `ok` lines, and all CTests pass without Debug assertions or leaks.

- [ ] **Step 8: Commit basic closure execution**

```bash
git add CMakeLists.txt src/compiler src/vm tests/c/test_proto.c tests/c/test_compiler.c tests/ms/closures
git commit -m '✨ feat(closures): capture and share outer locals'
```

### Task 2: Forward captures through nested functions and lambdas

**Files:**
- Create: `tests/ms/closures/nested_chain.ms`, `lambda_capture.ms`, `shadowing.ms`
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`
- Test: `tests/c/test_compiler.c`

- [ ] **Step 1: Write nested, lambda, and name-resolution fixtures**

Create `nested_chain.ms`:

```ms
func outer() {
    value := 1
    func middle() {
        func inner() {
            value += 1
            return value
        }
        return inner
    }
    return middle
}

middle := outer()
inner := middle()
assert(inner() == 2)
assert(inner() == 3)
print("nested chain ok")
```

Create `lambda_capture.ms`. Direct lambda reads capture `value`; lambda writes go through a captured setter because lambda bodies are expressions:

```ms
func makeLambdaAccessors() {
    value := 5
    func set(nextValue) {
        value = nextValue
        return value
    }
    read := lambda: value
    write := lambda nextValue: set(nextValue)
    return read, write
}

reader, writer := makeLambdaAccessors()
assert(reader() == 5)
assert(writer(9) == 9)
assert(reader() == 9)
print("lambda capture ok")
```

Create `shadowing.ms`:

```ms
VALUE := 1

func shadowLocal() {
    value := 10
    func inner() {
        value := 20
        return value
    }
    assert(inner() == 20)
    assert(value == 10)
}

func captureInsteadOfGlobal() {
    value := 10
    func inner() {
        value += 1
        return value
    }
    assert(inner() == 11)
    assert(VALUE == 1)
}

func writeGlobal() {
    value := 10
    func inner() {
        global VALUE
        VALUE = 99
    }
    inner()
    assert(value == 10)
}

shadowLocal()
captureInsteadOfGlobal()
writeGlobal()
assert(VALUE == 99)
print("shadowing ok")
```

- [ ] **Step 2: Verify forwarding is red**

Run:

```bash
python run_tests.py --filter 'closures/nested_chain.ms'
python run_tests.py --filter 'closures/lambda_capture.ms'
python run_tests.py --filter 'closures/shadowing.ms'
```

Expected: nested capture resolves incorrectly or reports undefined `value`; direct lambda and shadowing cases expose any missing resolution path. Record actual failure output before editing.

- [ ] **Step 3: Implement recursive descriptor forwarding**

Replace direct-only lookup with a recursive helper having this contract:

```c
static int msCompilerResolveUpvalue(struct MsCompiler* c, struct MsFuncCtx* fn,
    const struct MsString* name);
```

For `fn->parent == NULL`, return `-1`. If the parent has a matching local, mark it captured and return a descriptor in `fn` with `inStack=1` and the parent local index. Otherwise recursively resolve in the parent; when that returns a parent upvalue index, add or reuse `{inStack=0,index=parentUpvalue}` in `fn`. Deduplicate both descriptor forms before appending. A marked-global current function bypasses this helper; current locals still shadow all outer names.

Extend the compiler C test to compile three levels and assert the middle descriptor is `{1,0}` and the inner descriptor is `{0,0}`.

- [ ] **Step 4: Assemble forwarded upvalues in MAKE**

In the MAKE assembly loop, accept `inStack=0` by validating `index < frame->upvalueCount` and calling:

```c
upvalues[i] = msUpvalueRef(frame->upvalues[index]);
```

Validate every descriptor before or during assembly, keep failure cleanup balanced, and attach the completed array with `msFunctionAttachUpvalues`.

- [ ] **Step 5: Verify nested behavior and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/nested_chain.ms'
python run_tests.py --filter 'closures/lambda_capture.ms'
python run_tests.py --filter 'closures/shadowing.ms'
python run_tests.py --filter 'closures/*.ms'
ctest --test-dir build --output-on-failure
```

Expected: every closure script and CTest passes. Then:

```bash
git add src/compiler/ms_compiler.c src/vm/ms_vm.c tests/c/test_compiler.c tests/ms/closures
git commit -m '✨ feat(closures): forward nested upvalue captures'
```

### Task 3: Close captured locals at block and loop exits

**Files:**
- Create: `tests/ms/closures/loop_capture.ms`, `block_scope.ms`, `break_continue.ms`
- Modify: `src/compiler/ms_scope.h`, `src/compiler/ms_scope.c`, `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`

- [ ] **Step 1: Write block and loop closure fixtures**

Create `loop_capture.ms`:

```ms
// Test-only module state holds closures from individual iterations.
FIRST_LOOP := nil
SECOND_LOOP := nil
FIRST_BLOCK := nil
SECOND_BLOCK := nil

func captureLoops() {
    global FIRST_LOOP
    global SECOND_LOOP
    global FIRST_BLOCK
    global SECOND_BLOCK
    for i := 0; i < 2; i++ {
        iteration := i * 10
        func readLoop() {
            return i
        }
        func readBlock() {
            return iteration
        }
        if i == 0 {
            FIRST_LOOP = readLoop
            FIRST_BLOCK = readBlock
        } else {
            SECOND_LOOP = readLoop
            SECOND_BLOCK = readBlock
        }
    }
}

captureLoops()
assert(FIRST_LOOP() == 2)
assert(SECOND_LOOP() == 2)
assert(FIRST_BLOCK() == 0)
assert(SECOND_BLOCK() == 10)
print("loop capture ok")
```

Create `block_scope.ms`:

```ms
// Test-only module state holds closures beyond their defining blocks.
IF_READER := nil
BARE_READER := nil

func captureBlocks() {
    global IF_READER
    global BARE_READER
    if true {
        value := 42
        func readIf() {
            return value
        }
        IF_READER = readIf
    }
    {
        value := 77
        func readBare() {
            return value
        }
        BARE_READER = readBare
    }
    assert(IF_READER() == 42)
    assert(BARE_READER() == 77)
}

captureBlocks()
assert(IF_READER() == 42)
assert(BARE_READER() == 77)
print("block scope ok")
```

Create `break_continue.ms`:

```ms
// Test-only module state holds closures across abrupt loop exits.
CONTINUED_READER := nil
BROKEN_READER := nil

func captureAbruptExits() {
    global CONTINUED_READER
    global BROKEN_READER
    for i := 0; i < 5; i++ {
        if i == 0 {
            continue
        }
        value := i * 10
        func read() {
            return value
        }
        if i == 1 {
            CONTINUED_READER = read
            continue
        }
        BROKEN_READER = read
        break
    }
}

captureAbruptExits()
assert(CONTINUED_READER() == 10)
assert(BROKEN_READER() == 20)
print("break continue ok")
```

- [ ] **Step 2: Verify missing CLOSE emission is red**

Run:

```bash
python run_tests.py --filter 'closures/loop_capture.ms'
python run_tests.py --filter 'closures/block_scope.ms'
python run_tests.py --filter 'closures/break_continue.ms'
```

Expected: closures called before outer return observe reused stack slots, or abrupt exits leave open pointers that fail a later assertion. Record actual output.

- [ ] **Step 3: Emit CLOSE for ordinary scope exits**

Add this scope query:

```c
int msScopeCapturedBaseAtDepth(const struct MsScopeCtx* ctx, int depth);
```

It scans active locals whose `depth == depth` and returns the smallest captured slot, or `-1`. In `msCompilerPopScope`, query the current depth before `msScopeEndBlock`; when a captured slot exists, emit:

```c
msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)capturedBase, 0, 0);
```

Emit before reducing `localCount`, and do not emit anything for a block without captures. Extend compiler instruction-shape coverage to assert a captured block contains CLOSE while an otherwise identical uncaptured block does not.

- [ ] **Step 4: Emit CLOSE on break and continue paths**

Extend `MsLoopContext` with the scope depth at loop entry and the depth to which `break` exits:

```c
int scopeDepth;
int breakScopeDepth;
```

For `while` and bare `for`, both depths are the entry depth. For clause `for`, `scopeDepth` includes the loop-init scope and `breakScopeDepth = scopeDepth - 1`; `continue` exits only the body and nested blocks, while `break` also exits the init scope.

Add a helper that walks from current `scopeDepth` down to a target depth and emits CLOSE for each captured block using the query from Step 3. Call it before every break/continue jump or back edge, with `breakScopeDepth` for break and `scopeDepth` for continue. Normal scope-exit emission remains in place for non-jumping paths.

- [ ] **Step 5: Verify scope lifetime and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/loop_capture.ms'
python run_tests.py --filter 'closures/block_scope.ms'
python run_tests.py --filter 'closures/break_continue.ms'
python run_tests.py --filter 'closures/*.ms'
python run_tests.py --filter 'functions/*.ms'
ctest --test-dir build --output-on-failure
```

Expected: loop closures share final `i == 2`, block closures retain per-iteration values, all abrupt-exit values survive, and uncaptured function tests remain green. Then:

```bash
git add src/compiler tests/c/test_compiler.c tests/ms/closures
git commit -m '✨ feat(closures): close captured block locals'
```

### Task 4: Preserve upvalues across tail calls and stack growth

**Files:**
- Create: `tests/ms/closures/escape.ms`, `stack_growth.ms`
- Modify: `src/vm/ms_vm.c`

- [ ] **Step 1: Write escape and relocation fixtures**

Create `escape.ms`:

```ms
func identity(value) {
    return value
}

func makeEscaped() {
    value := 42
    func read() {
        return value
    }
    return read
}

func makeTailEscaped() {
    value := 77
    func read() {
        return value
    }
    return identity(read)
}

escaped := makeEscaped()
tailEscaped := makeTailEscaped()
assert(escaped() == 42)
assert(tailEscaped() == 77)
print("escape ok")
```

Create `stack_growth.ms`. Non-tail recursive calls force `msVmEnsureStack` after the outer upvalue is open:

```ms
// Test-only module state holds a closure while nested calls grow the stack.
STACK_READER := nil

func growStack(depth) {
    if depth == 0 {
        return 0
    }
    return growStack(depth - 1) + 1
}

func captureAndGrow() {
    global STACK_READER
    value := 41
    func readAndIncrement() {
        value += 1
        return value
    }
    STACK_READER = readAndIncrement
    assert(growStack(80) == 80)
    assert(readAndIncrement() == 42)
}

captureAndGrow()
assert(STACK_READER() == 43)
print("stack growth ok")
```

- [ ] **Step 2: Verify tail-call and relocation failures**

Run:

```bash
python run_tests.py --filter 'closures/escape.ms'
python run_tests.py --filter 'closures/stack_growth.ms'
```

Expected: the tail-returned closure observes a reused slot; stack growth produces a wrong value, invalid read, or Debug assertion. Record actual output.

- [ ] **Step 3: Close before MS tail-frame reuse**

In `msVmTailCallFunctionAt`, keep argument binding and `msVmEnsureStack` before teardown so argument pointers are no longer needed and open locations have been relocated. Immediately before copying bound values over the current window, call:

```c
msUpvalueClose(co, co->stack + base);
```

The shared `msVmReturnValue` close from Task 1 already covers ordinary RETURN and C-function tail returns.

- [ ] **Step 4: Relocate open pointers after stack reallocation**

In `msVmEnsureStack`, preserve `oldStack = co->stack`; after successful `msRealloc`, assign `co->stack` and `stackCap`, then call:

```c
msUpvalueFixStack(co, oldStack);
```

Do not compute pointer differences when the list is empty; closed nodes are not linked and must not be adjusted.

- [ ] **Step 5: Verify all exit paths and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/escape.ms'
python run_tests.py --filter 'closures/stack_growth.ms'
python run_tests.py --filter 'closures/*.ms'
python run_tests.py --filter 'functions/tail_call.ms'
ctest --test-dir build --output-on-failure
```

Expected: both new scripts pass, deep tail recursion still works, and all CTests pass. Then:

```bash
git add src/vm/ms_vm.c tests/ms/closures
git commit -m '🐛 fix(closures): preserve values across frame reuse'
```

### Task 5: Close frames during errors and final teardown

**Files:**
- Create: `tests/ms/closures/err_capture_abort.ms`, `err_capture_abort.exit`, `err_capture_abort.err`
- Modify: `src/vm/ms_vm.c`

- [ ] **Step 1: Write the runtime-error fixture**

Create `err_capture_abort.ms`:

```ms
func failWithLiveClosure() {
    value := 42
    func read() {
        return value
    }
    result := nil + 1
}

failWithLiveClosure()
```

Set `err_capture_abort.exit` to:

```text
1
```

Set `err_capture_abort.err` to:

```text
TypeError:
```

- [ ] **Step 2: Verify error unwinding is red**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/err_capture_abort.ms'
```

Expected: the script has the right exit code only by accident; Debug teardown asserts that an upvalue is freed while open, or allocation cleanup exposes the dangling frame pointer. Record actual behavior.

- [ ] **Step 3: Centralize frame-discard closing**

Add a VM helper:

```c
static void msVmDiscardFrames(struct MsCoroutine* co, int stopAt) {
  while (co->frameCount > stopAt) {
    struct MsCallFrame* frame = &co->frames[co->frameCount - 1];
    msUpvalueClose(co, co->stack + frame->baseIndex);
    --co->frameCount;
  }
}
```

Use it for invalid instruction-pointer errors and the common `result != MS_OK` path before restoring `entryTop`. Use the same loop in `msCoroutineDestroy` down to zero before freeing stack storage. Assert `co->openUpvalues == NULL` after all live frames are discarded. Do not close caller frames at or below `stopAt` during a nested `msVmRun` error.

- [ ] **Step 4: Verify error cleanup and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'closures/err_capture_abort.ms'
python run_tests.py --filter 'closures/*.ms'
ctest --test-dir build --output-on-failure
```

Expected: the negative script returns 1 with `TypeError:`, all positive scripts still pass, and no Debug assertion or live-allocation regression occurs. Then:

```bash
git add src/vm/ms_vm.c tests/ms/closures
git commit -m '🐛 fix(closures): close upvalues during error unwinding'
```

### Task 6: Align documentation and run final verification

**Files:**
- Remove: `tests/ms/functions/err_outer_local.ms`, `.err`, `.exit`
- Modify: `docs/tasks/05-bytecode-proto.md`, `docs/tasks/13-functions-calls.md`, `docs/tasks/14-closures.md`, `docs/tasks/README.md`
- Modify: `docs/superpowers/plans/2026-11-13-task-14-closures.md`

- [ ] **Step 1: Remove the obsolete negative and align task documentation**

Delete all three `err_outer_local` files; `write_capture.ms` now contains the positive scenario. In task 05, document `upvalueDescs`/`upvalueCount` and change MAKE text to “defaults are popped; upvalues are assembled from child descriptors.” In task 13, use the actual `upvalueCount` field name and remove the old “pop upvalues before defaults” stack language. Point both documents to task 14 for the finalized behavior.

Do not mark task 14 complete until Steps 2–5 pass. After verification, check every acceptance item actually demonstrated, set task 14 and the index to ✅, and note Windows MSVC Debug/Release verification without ASAN claims.

- [ ] **Step 2: Run the complete Debug verification**

Run:

```bash
cmake --build build
python run_tests.py
ctest --test-dir build --output-on-failure
python tools/check_build_artifacts.py .
git diff --check
```

Expected: every MS script passes, including 12 positive closure scripts and `err_capture_abort.ms`; all 14 CTests pass; artifact and whitespace checks produce no failures. Confirm no list/dict literal was introduced in closure scripts and no new C test file exists.

- [ ] **Step 3: Configure and run the complete Release verification**

Run:

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
python run_tests.py --mslang build/release/mslang.exe
ctest --test-dir build/release --output-on-failure
python tools/check_build_artifacts.py .
```

Expected: the same full script suite and all 14 CTests pass in Release; all outputs remain under `build/`.

- [ ] **Step 4: Review the final change set**

Run:

```bash
git status --short --branch
git diff --stat main...HEAD
git diff --check main...HEAD
git log --oneline main..HEAD
```

Inspect the full diff for these invariants: no `MsTypeTag` addition, no direct `malloc`, no upvalues passed on the eval stack, every OOM assembly path unrefs in reverse, every return/tail/error/destroy path closes, and no unrelated files changed. Update this plan with actual test counts and any implementation deviations required by existing code.

- [ ] **Step 5: Commit documentation and verified completion**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-13-task-14-closures.md tests/ms/functions
git commit -m '📝 docs(closures): complete task 14'
```

- [ ] **Step 6: Merge only after a clean verified Worktree**

Confirm `git status --short` is empty and `main` has not gained unmerged implementation work. From the primary checkout, merge the branch without rewinding user work:

```bash
git -C C:/Workspace/Repositories/mslang-cc merge --no-ff task-14-closures -m '🔀 merge(closures): complete task 14'
```

If the prescribed gitmoji list has no merge icon, use `🔧 chore(closures): merge task 14` instead. Resolve only conflicts caused by this task, rerun the full Debug suite on `main`, and do not remove the Worktree or branch until final verification passes.
