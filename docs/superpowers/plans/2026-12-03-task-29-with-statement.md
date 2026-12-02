# Task 29 With Statement Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** Compile and execute mslang `with` statements with correct protocol, exception, nested cleanup, and control-flow semantics.

**Architecture:** Desugar each `MS_AST_WITH` into hidden locals, an exception-table protected body, and static normal/exception exit paths. Generalize the existing finally completion stack so with and finally cleanups share one inner-to-outer control-flow mechanism, and append one VM opcode that exposes exception class, instance, and traceback.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-12-03-task-29-with-statement-design.md` and `docs/tasks/29-with-statement.md`.

**Worktree:** `.worktrees/task-29-with-statement`; branch `task-29-with-statement`.

**Starting point:** `fcf9230`; the untouched baseline passed 21/21 CTests and 369/369 scripts.

**Execution record:** Implemented through `7394fb9` (acceptance fixtures), `a6caeb6` (exception-info opcode and VM), `1614e8a` (basic compilation), `d3cd1ea` (exception semantics), `8c19a0f` (control-flow cleanup), and `04b788f` (review hardening).

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 21/21 CTests and 380/380 scripts. The changed opcode header passes a standalone `/W4 /WX` probe; artifact, UTF-8/LF, whitespace, and C/MS line-width checks pass. Linux, macOS, and ASAN remain unverified.

**Review:** Complete-diff review added module-global redeclaration coverage, GC pressure, inherited protocols, multi-return and return-replacement paths, nested exit replacement, and zero/two-argument exit arity checks. The exception-path fixture also drove active-exception lookup across call frames so `__exit__` replacement receives the correct implicit context.

**Merge:** Merge commit `faf8069` is on `main`; merged `main` passes 21/21 Debug CTests and 380/380 scripts. The task worktree and development branch were deleted.

---

## File map

- Modify `src/compiler/ms_compiler.c`: compile with statements and generalize cleanup completions.
- Modify `src/vm/ms_opcode.{c,h}`: append `MS_OP_EXC_INFO` and its ABC metadata.
- Modify `src/vm/ms_vm.c`: validate the exception slot, materialize traceback, and push exception triples.
- Modify `tests/c/test_opcode.c`, `test_compiler.c`, `test_vm.c`: pin metadata, bytecode shape, exception triples, and invalid internal inputs.
- Create `tests/ms/with/`: all positive and negative acceptance fixtures from the task contract.
- Modify `docs/tasks/29-with-statement.md`, `docs/tasks/README.md`, the design, and this plan with actual adaptations and verification evidence.

Run commands from the worktree root. Keep generated files below `build/`; run manual compiler probes from `build/` with `/Fo` and `/Fd` pointing there.

### Task 1: Acceptance fixtures and red baseline

**Files:**
- Create: `tests/ms/with/*.ms`, required `.exit` and `.err` companions
- Modify: this plan

- [x] **Step 1: Add normal, exception, suppression, nested, control-flow, and exit-error scripts**

Create `basic.ms`, `exception_args.ms`, `suppress.ms`, `nested.ms`, `control_flow.ms`, and `exit_raises.ms`. Every positive script ends with a distinctive `print("ok: <name>")`. Use local recording manager classes and lists rather than module mutable state. Include these exact behaviors:

```ms
class Recorder {
    func __init__(self, events, name, result = false) {
        self.events = events
        self.name = name
        self.result = result
    }

    func __enter__(self) {
        self.events.append(f"enter:{self.name}")
        return self.name
    }

    func __exit__(self, excType, excValue, traceback) {
        self.events.append(["exit", self.name, excType, excValue, traceback])
        return self.result
    }
}

events := []
with Recorder(events, "outer", true) as value {
    events.append(f"body:{value}")
}
assert(value == "outer")
assert(events[0] == "enter:outer")
assert(events[1] == "body:outer")
assert(events[2][0] == "exit" and events[2][1] == "outer")
assert(events[2][2] is nil and events[2][3] is nil and events[2][4] is nil)
```

Cover one evaluation per manager, no-as entry-value discard, scope visibility after the block, true normal-exit result ignored, exact exception identity/type/message/traceback keys and raise line, true/false suppression matrix including `__bool__`, two/three-level LIFO, inner suppression producing nil arguments at the outer exit, return values, break/continue traces, mixed finally ordering, and replacement-exception `__context__`.

- [x] **Step 2: Add protocol and uncaught negative scripts**

Create `missing_enter.ms`, `missing_exit.ms`, and `propagate_uncaught.ms`, each with a `.exit` containing `1` and an `.err` containing the required exception name. Test missing-exit ordering in a separate positive caught-exception script so the fixture can assert that `__enter__` never ran. Add non-callable methods and wrong `__exit__` arity to `exit_raises.ms` using caught `TypeError` assertions rather than process exits.

- [x] **Step 3: Run new scripts and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "with/*.ms"
```

Expected: positive scripts fail at compilation because `MS_AST_WITH` reaches the generic unsupported-statement path. Negative scripts may fail for that same compile reason initially; once support lands, their `.err` companions must pin the documented runtime exception instead.

- [x] **Step 4: Commit acceptance fixtures and plan**

```bash
git add docs/superpowers/plans/2026-12-03-task-29-with-statement.md tests/ms/with
git commit -m "✅ test(with): add task 29 acceptance fixtures"
```

### Task 2: Exception-info opcode and VM execution

**Files:**
- Modify: `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`
- Test: `tests/c/test_opcode.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write failing metadata and hand-built-proto tests**

In `test_opcode.c`, add `MS_OP_EXC_INFO` to the v0.2 exclusion list and change the pinned totals to 80 opcodes, 17 exclusions, and 63 v0.1 opcodes. Assert:

```c
MS_ASSERT_EQ(0, strcmp(msOpName(MS_OP_EXC_INFO), "MS_OP_EXC_INFO"));
MS_ASSERT_EQ(MS_OPFMT_ABC, msOpFormatOf(MS_OP_EXC_INFO));
```

In `test_vm.c`, build a proto with one local holding a `ValueError`, emit `EXC_INFO 0`, then build a list from the three pushed values and return it. Assert element 0 is the exception class object, element 1 is the identical exception instance, and element 2 is a list containing the captured frame dictionaries. Add out-of-range and non-exception-slot cases that return `MS_ERROR_RUNTIME` without corrupting the stack.

- [x] **Step 2: Run focused tests red**

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
```

Expected: compilation fails because `MS_OP_EXC_INFO` is absent.

- [x] **Step 3: Append metadata and implement the VM branch**

Append after `MS_OP_BUILD_STRING`:

```c
MS_OP_EXC_INFO,
```

Add the table entry:

```c
[MS_OP_EXC_INFO] = { "MS_OP_EXC_INFO", MS_OPFMT_ABC }
```

Implement the dispatch branch using the existing exception and stack helpers. The core operations are:

```c
int excSlot = msOpDecodeA(instr);
struct MsObject* value = co->stack[frame->baseIndex + excSlot];
struct MsException* exception = msExceptionFromObject(L, value);
MsResult captureResult = msExceptionCaptureTraceback(L, co, exception);
frame = &co->frames[co->frameCount - 1];
co->stack[co->stackTop++] = (struct MsObject*)exception->instance.klass;
co->stack[co->stackTop++] = value;
co->stack[co->stackTop++] = exception->traceback;
```

Before these operations, reject `excSlot >= frame->proto->localCount`, null/non-exception values, and insufficient stack capacity. Ensure three slots with `msVmEnsureStack`, refresh `frame` after stack growth and traceback capture, and preserve the exception as a frame-local GC root throughout. `EXC_INFO` has compiler stack delta `+3`; do not replace the existing captured traceback.

- [x] **Step 4: Run focused and exception regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(opcode|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "exception/*.ms"
```

Expected: all focused tests and existing exception scripts pass; with scripts remain red until compiler dispatch exists.

- [x] **Step 5: Commit opcode and VM support**

```bash
git add src/vm/ms_opcode.c src/vm/ms_opcode.h src/vm/ms_vm.c tests/c/test_opcode.c tests/c/test_vm.c
git commit -m "✨ feat(vm): expose active exception information"
```

### Task 3: Basic with compilation and normal exit

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/with/basic.ms`

- [x] **Step 1: Add failing compiler bytecode tests**

Compile `with manager as value { pass }` inside a function and assert the ordered subsequence:

```c
MS_OP_LOAD_GLOBAL, MS_OP_STORE_LOCAL,
MS_OP_LOAD_LOCAL, MS_OP_GET_ATTR, MS_OP_STORE_LOCAL,
MS_OP_LOAD_LOCAL, MS_OP_LOAD_METHOD, MS_OP_CALL_METHOD, MS_OP_STORE_LOCAL,
MS_OP_LOAD_LOCAL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL,
MS_OP_CALL, MS_OP_POP
```

Assert one `MsTryBlock` protects only the body, `localCount` includes hidden manager/exit/exception/return slots, and `stackSize` accounts for the exit callable plus three arguments. Compile no-as and module-scope forms; assert entry result `POP` versus `STORE_GLOBAL` and duplicate `as` declarations use existing diagnostics.

- [x] **Step 2: Run compiler and basic script tests red**

```bash
cmake --build build
ctest --test-dir build -R test_compiler --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "with/basic.ms"
```

Expected: compilation reports unsupported `MS_AST_WITH`.

- [x] **Step 3: Implement hidden-slot setup and normal-path emission**

Add file-static helpers with these shapes:

```c
static void msCompilerCompileWithExit(struct MsCompiler* c, int exitSlot) {
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)exitSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_CALL, 3, 0, -3);
  msCompilerEmitABC(c, MS_OP_POP, 1, 0, -1);
}
```

Implement `msCompilerCompileWith` using `withStmt.context`, `name`, `nameLen`, and `body`. Allocate manager, exit, exception, and return slots up front; evaluate/store the manager once; create interned `"__exit__"` and `"__enter__"` names through the existing attribute-name constant path; bind exit before calling enter; bind `name` through `msCompilerBindName`, otherwise `POP`. Emit the body between recorded `tryStart`/`tryEnd`, then the normal exit and a jump over the handler. Add the statement dispatch case. The handler added in Task 4 must leave stack depth equal to the entry depth on every path.

- [x] **Step 4: Run basic and regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm|opcode)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "with/basic.ms"
python run_tests.py --mslang build/mslang.exe --filter "class/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "inheritance/*.ms"
```

Expected: basic normal paths and all relevant regressions pass. Exception-path fixtures still fail until Task 4.

- [x] **Step 5: Commit basic compilation**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c tests/ms/with
git commit -m "✨ feat(compiler): compile basic with statements"
```

### Task 4: Exception handler, suppression, and chaining

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/with/{exception_args,suppress,exit_raises}.ms`

- [x] **Step 1: Add failing handler-shape and behavior tests**

Compile a raising with body and assert the handler subsequence:

```c
MS_OP_LOAD_LOCAL, MS_OP_EXC_INFO, MS_OP_CALL,
MS_OP_JUMP_IF_TRUE, MS_OP_RERAISE
```

Assert the body entry has `handlerPc != MS_PROTO_PC_NONE`, `finallyPc == MS_PROTO_PC_NONE`, and the correct `excSlot`; assert a narrower handler guard has no entry PCs but retains `excSlot`. Run `exception_args.ms`, `suppress.ms`, and `exit_raises.ms` to pin identity, traceback, truthiness, reraise, arity, and replacement context before implementation.

- [x] **Step 2: Implement handler and guard emission**

At `handlerPc`, load the bound exit, emit `EXC_INFO excSlot` with delta `+3`, call with three arguments, and conditional-jump to the common after label. Emit `RERAISE excSlot` on the false path. Register the body entry and this guard using the existing builder API:

```c
struct MsTryBlock handlerGuard = {
  .pcStart = (uint32_t)handlerPc,
  .pcEnd = (uint32_t)handlerEndPc,
  .handlerPc = MS_PROTO_PC_NONE,
  .finallyPc = MS_PROTO_PC_NONE,
  .excSlot = (uint16_t)excSlot,
  .pendingSlot = MS_NO_SLOT,
};
```

Keep normal exit code outside the body protection range. Do not clear or recapture the exception on reraise. Verify `__exit__` replacement exceptions propagate through outer handlers and acquire the original exception as implicit context.

- [x] **Step 3: Run all exception-oriented with tests and full Debug regression**

```bash
cmake --build build
python run_tests.py --mslang build/mslang.exe --filter "with/exception_args.ms"
python run_tests.py --mslang build/mslang.exe --filter "with/suppress.ms"
python run_tests.py --mslang build/mslang.exe --filter "with/exit_raises.ms"
python run_tests.py --mslang build/mslang.exe --filter "with/missing_*.ms"
python run_tests.py --mslang build/mslang.exe --filter "with/propagate_uncaught.ms"
ctest --test-dir build --output-on-failure
```

Expected: all executed exception and protocol cases pass; control-flow-only failures remain for Task 5.

- [x] **Step 4: Commit exception semantics**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c tests/ms/with
git commit -m "✨ feat(compiler): handle with exceptions and suppression"
```

### Task 5: Control-flow cleanup and nested semantics

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/c/test_compiler.c`, `tests/ms/with/{control_flow,nested}.ms`

- [x] **Step 1: Add failing control-flow and nested tests**

Extend compiler tests to assert that `return call()` inside with uses `CALL`, not `TAIL_CALL`, and that return/break/continue paths contain a nil-argument exit call before the original control transfer. Include mixed `try { with ... } finally` bytecode and nested with protected ranges. Run both scripts red and confirm the failures are missing or misordered cleanup, not parser errors.

- [x] **Step 2: Generalize the cleanup context**

Extend the existing context without introducing a parallel stack:

```c
struct MsTryContext {
  struct MsTryContext* parent;
  const struct MsAst* finallyBlock;
  struct MsControlCompletion* completions;
  int returnSlot;
  int exitSlot;
  bool disabled;
};
```

Initialize `exitSlot = -1` for ordinary try/finally and to the bound method slot for with. Replace finally-only lookup with cleanup lookup matching `(finallyBlock != NULL || exitSlot >= 0) && !disabled`. Replace direct finally copying with a dispatcher that disables the current layer, compiles either the finally AST or `msCompilerCompileWithExit`, then restores the flag. Queue return/break/continue at the nearest cleanup and continue outward from `context->parent`; preserve the existing return-value slot copying and upvalue-close lists.

Set the with context while compiling its body and completion copies, restore the parent afterward, and free every queued completion exactly once. Nested with needs no special runtime branch: each layer owns independent hidden slots and its own exception-table entry.

- [x] **Step 3: Run with suite and full Debug regression**

```bash
cmake --build build
python run_tests.py --mslang build/mslang.exe --filter "with/*.ms"
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: all with fixtures, all CTests, and all existing scripts pass. Record exact totals in this plan.

- [x] **Step 4: Commit control-flow and nesting support**

```bash
git add src/compiler/ms_compiler.c tests/c/test_compiler.c tests/ms/with
git commit -m "✨ feat(compiler): run with exits across control flow"
```

### Task 6: Review, cross-configuration verification, and merge

**Files:**
- Modify: `docs/tasks/29-with-statement.md`, `docs/tasks/README.md`, design, plan, and any code with review findings

- [x] **Step 1: Review the complete diff**

```bash
git diff --check main...HEAD
git diff --stat main...HEAD
git diff main...HEAD -- src tests
```

Check GC roots across traceback allocation, three-slot stack capacity, stack deltas, handler guard widths, return-value preservation, tail-call suppression, upvalue closing, protocol lookup order, every task test bullet, and unchanged try/finally behavior. Add a failing regression for every confirmed defect before fixing it. Check all changed files for UTF-8/LF, trailing whitespace, 120-column C/MS lines, and build artifacts outside `build/`.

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

Mark only locally verified task checkboxes. Record exact CTest/script totals and artifact/whitespace/line-width checks in the plan. Explicitly leave Linux, macOS, and ASAN unverified when unavailable.

```bash
git add docs src tests
git commit -m "📝 docs(with): complete task 29"
```

- [x] **Step 5: Merge and clean up**

Confirm the main worktree is clean, merge with a non-fast-forward commit using `🔧 chore(with): merge task 29`, run merged-main Debug CTests and all scripts, record the merge if needed, then remove `.worktrees/task-29-with-statement` and delete `task-29-with-statement`. Do not push to a remote.
