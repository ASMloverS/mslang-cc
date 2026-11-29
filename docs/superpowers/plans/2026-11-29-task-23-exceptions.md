# Task 23 Exceptions Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** Deliver mslang's complete script exception system with builtin hierarchy, zero-cost try tables, ordered except dispatch, all-path finally, chaining, traceback, SystemExit, and catchable runtime errors.

**Architecture:** Reuse the existing try/raise AST and register-based local slots. Extend `MsProto` with immutable exception-table entries, compile finally into out-of-line copies outside their own protected ranges, and centralize VM unwinding so explicit raises and runtime failures share the same path. Store traceback as ordinary GC-managed lists and dicts.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-29-task-23-exceptions-design.md`

**Worktree:** `.worktrees/task-23-exceptions`; branch `task-23-exceptions`.

**Baseline:** `fade9a4`; Windows MSVC Debug 18/18 CTests and 252/252 scripts pass.

**Execution record:** Implemented on 2026-11-29 through commits `2f9daa4` (acceptance fixtures), `316cf89` (Proto/opcode), `e6f4407` (object model and GC), `9755bdd` (raise/unwind), `9762bc3` (except dispatch), `db2774b` (exceptional finally), `e16988e` (control-flow finally), `51c4230` (chains/traceback/SystemExit), `ff02dd5` (runtime errors), `f0b0e60` and `f789755` (review fixes), `667658e` (simplification), and `350c247` (shared exports).

**Review:** Two independent review passes covered GC roots, unwinding, control-flow overrides, upvalue closure, chaining, traceback, C callbacks, table boundaries, and REPL behavior. All findings were addressed; code simplification was then applied without behavior changes.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 18/18 CTests and 268/268 scripts. The exception headers pass an MSVC `/W4 /WX` standalone include probe; artifact and whitespace checks pass. Linux, macOS, and ASAN remain unverified. Sixteen exception acceptance fixtures are included in the script count.

---

## File map

- Create `src/object/ms_exception.{c,h}`: builtin exception classes, instances, matching, attributes, traceback, uncaught formatting.
- Modify `src/object/ms_class.{c,h}`, `ms_object.c`, `ms_str_op.c`: base links, extended instance layout, attribute dispatch, GC traversal, exception string conversion.
- Modify `src/vm/ms_state_internal.h`, `ms_state.c`, `src/api/ms_state.c`, `src/api/ms_error.c`, `src/gc/ms_gc.c`: stable type table, error objects, roots, initialization.
- Modify `src/vm/ms_proto.{c,h}`, `ms_opcode.{c,h}`: complete try entries and exception-match opcode.
- Modify `src/compiler/ms_compiler.c`: try contexts, raise/except/finally code generation, control-flow trampolines.
- Modify `src/vm/ms_vm.c`, `ms_vm.h`: raise/unwind, new opcodes, exception construction calls, runtime-error propagation.
- Modify `src/cli/main.c`, `src/cli/ms_repl.c`: uncaught formatting, SystemExit, REPL recovery.
- Modify `CMakeLists.txt`: compile the exception module.
- Create `tests/ms/exception/`: language acceptance fixtures and companion files.
- Modify `tests/c/test_proto.c`, `test_opcode.c`, `test_object.c`, `test_gc.c`, `test_c_api.c`: low-level invariants and compatibility.
- Modify `docs/tasks/23-exceptions.md`, `docs/tasks/README.md`, and this plan: completion and actual verification records.

Run all commands from the Worktree root. Configure static Debug in `build/`, static Release in `build/release/`, and shared Debug in `build/shared/`; all outputs stay below `build/`.

### Task 1: Add failing exception acceptance fixtures

**Files:**
- Create: `tests/ms/exception/*.ms` and companion `.out`/`.err`/`.exit`/`.stdin` files

- [x] **Step 1: Add construction, matching, and raise fixtures**

Create `try_except_basic.ms` with assertions equivalent to:

```ms
caught := ""
try {
    raise ValueError("bad")
} except ValueError as e {
    assert(e.message == "bad")
    assert(str(e) == "ValueError: bad")
    e.message = "changed"
    assert(e.message == "changed")
    caught = "yes"
}
assert(caught == "yes")
empty := ValueError()
assert(str(empty) == "ValueError")
print("ok: try_except_basic")
```

Create `except_matching.ms` covering ordered clauses, `except ArithmeticError` catching `ZeroDivisionError`, both members of `except (TypeError, KeyError)`, and nested outer handlers proving bare except excludes `SystemExit` and `KeyboardInterrupt`. Include:

```ms
try {
    try {
        raise SystemExit
    } except {
        assert(false, "bare except caught SystemExit")
    }
} except SystemExit {
    pass
}
print("ok: except_matching")
```

Create `raise_forms.ms` covering `raise ValueError("m")`, `raise ValueError`, saving and re-raising an instance with unchanged traceback identity, and nested `try` statements asserting `raise 42`, `raise "bad"`, and `raise ValueError("x") from "bad"` become `TypeError`. Print `ok: raise_forms` last.

Create `hierarchy.ms` referencing all 28 names from the design and exercising representative parent matches. Print `ok: hierarchy` last.

- [x] **Step 2: Add finally and propagation fixtures**

Create `finally.ms` with a list execution trace and functions covering normal completion, handled and unhandled exceptions, return, multiple return values, tail calls, break, continue, nested finally, return override, and raise override. The core return override case is:

```ms
func overrideReturn() {
    try {
        return "try"
    } finally {
        return "finally"
    }
}
assert(overrideReturn() == "finally")
```

Use separate functions for loop control so `break`/`continue` remain syntactically valid. Assert the complete trace, then print `ok: finally`.

Create `propagation.ms` with three nested functions, a finally trace at every level, an outer `except ValueError`, and a closure whose captured local is read after unwinding. Assert inner-to-outer finally order and the closed upvalue, then print `ok: propagation`.

- [x] **Step 3: Add chaining, traceback, and runtime-error fixtures**

Create `chaining.ms`:

```ms
original := ValueError("original")
try {
    try {
        raise original
    } except ValueError {
        raise RuntimeError("wrapped") from original
    }
} except RuntimeError as wrapped {
    assert(wrapped.__cause__ == original)
}
try {
    try {
        raise original
    } except ValueError {
        raise RuntimeError("implicit")
    }
} except RuntimeError as implicit {
    assert(implicit.__context__ == original)
    assert(implicit.__cause__ is nil)
}
print("ok: chaining")
```

Add write-back checks for `__cause__` and `__context__`, rejecting non-exception values.

Create `traceback.ms` with a named inner function raising at a fixed line and an outer function calling it. Assert `traceback` is a list, entries contain `file`, `line`, and `function`, the first function is the inner function, the last is `<module>`, and re-raise preserves object identity. Add allocation pressure before reading the traceback and print `ok: traceback`.

Create `runtime_errors.ms` with independent try/except blocks for `1 / 0`, `1 + "x"`, an undefined global read, `assert(false)`, and recursion. Assert the exact corresponding class and non-empty message, then print `ok: runtime_errors`.

- [x] **Step 4: Add top-level and REPL process fixtures**

Create `uncaught_top.ms` containing `raise ValueError("boom")`, `.exit` containing `1`, and `.err` containing `ValueError: boom`. Add `uncaught_chain.ms` with explicit cause and `.err` containing `The above exception was the direct cause of the following exception`. Traceback frame text is checked by the script-level structure tests and by a final direct CLI assertion on `File "` and `ValueError: boom`.

Create three `system_exit_*.ms` fixtures:

```ms
raise SystemExit
```

```ms
raise SystemExit(7)
```

```ms
raise SystemExit("stopped")
```

Their `.exit` files contain `0`, `7`, and `1`; only the string form has `.err` containing exactly `stopped`. None may print traceback.

Create `repl_exception.ms` with `.stdin`:

```ms
try {
    1 / 0
} except ZeroDivisionError as e {
    print(str(e))
}
print("recovered")
```

Its `.out` contains `ZeroDivisionError: division by zero` followed by `recovered`. Create `repl_system_exit.ms` with stdin `raise SystemExit(9)` and `.exit` `9`.

- [x] **Step 5: Run the new suite and record expected red behavior**

Run:

```bash
python run_tests.py --filter "exception/*.ms"
```

Expected: new language fixtures fail during compilation with `statement construct is not implemented in task 07`; process fixtures fail because exceptions are not yet raised. No fixture may be weakened or marked expected-failure in the driver.

- [x] **Step 6: Commit acceptance fixtures**

```bash
git add tests/ms/exception
git commit -m "✅ test(vm): add task 23 exception fixtures"
```

### Task 2: Extend Proto and opcode metadata

**Files:**
- Modify: `src/vm/ms_proto.h`, `src/vm/ms_proto.c`, `src/vm/ms_opcode.h`, `src/vm/ms_opcode.c`
- Test: `tests/c/test_proto.c`, `tests/c/test_opcode.c`

- [x] **Step 1: Write failing metadata and round-trip tests**

Add a Proto test that constructs:

```c
struct MsTryBlock entry = {
  .pcStart = 1,
  .pcEnd = 8,
  .handlerPc = 12,
  .finallyPc = 20,
  .excSlot = 3,
  .pendingSlot = 4,
};
MS_ASSERT_EQ(MS_OK, msProtoAddTryBlockEntry(&b, &entry));
```

Build the Proto, assert every field survives, dump it, and assert the dump contains `exc=3 pending=4`. Add an allocation-failure loop proving builder destroy leaves zero live blocks.

Change the opcode count test from 82 to 83, add `MS_OP_EXCEPTION_MATCH` to the excluded v0.1 list and its count from 19 to 20, and assert `msOpName(MS_OP_EXCEPTION_MATCH)` and `MS_OPFMT_ABC`.

- [x] **Step 2: Run focused tests and verify compile/red failures**

```bash
cmake --build build
ctest --test-dir build -R "test_(proto|opcode)" --output-on-failure
```

Expected: compilation fails because `MsTryBlock` lacks the new fields and `msProtoAddTryBlockEntry`/`MS_OP_EXCEPTION_MATCH` do not exist.

- [x] **Step 3: Implement the complete entry and opcode**

Use this layout and signature:

```c
#define MS_NO_SLOT 0xFFFFu

struct MsTryBlock {
  uint32_t pcStart;
  uint32_t pcEnd;
  uint32_t handlerPc;
  uint32_t finallyPc;
  uint16_t excSlot;
  uint16_t pendingSlot;
};

MsResult msProtoAddTryBlockEntry(struct MsProtoBuilder* b, const struct MsTryBlock* entry);
```

Keep `MS_PROTO_PC_NONE` as the absent-pc sentinel. Replace the old four-argument add function at all call sites, copy entries by value, preserve sticky OOM behavior, shrink with the existing array helpers, and print both slots in `msProtoDump`. Add `MS_OP_EXCEPTION_MATCH` immediately after `MS_OP_RERAISE`, with an ABC name-table entry.

- [x] **Step 4: Run focused and regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(proto|opcode|compiler|vm)" --output-on-failure
```

Expected: all selected tests pass; script acceptance remains red only for unimplemented language behavior.

- [x] **Step 5: Commit bytecode support**

```bash
git add src/vm/ms_proto.* src/vm/ms_opcode.* tests/c/test_proto.c tests/c/test_opcode.c
git commit -m "✨ feat(vm): extend exception bytecode metadata"
```

### Task 3: Implement exception types, instances, attributes, and GC

**Files:**
- Create: `src/object/ms_exception.c`, `src/object/ms_exception.h`
- Modify: `CMakeLists.txt`, `src/object/ms_class.*`, `src/object/ms_object.c`, `src/object/ms_str_op.c`
- Modify: `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`, `src/api/ms_state.c`, `src/api/ms_error.c`, `src/gc/ms_gc.c`
- Test: `tests/c/test_object.c`, `tests/c/test_gc.c`, `tests/c/test_c_api.c`, `tests/ms/exception/hierarchy.ms`

- [x] **Step 1: Add failing object-model and compatibility tests**

Add C tests that create a state and assert:

```c
struct MsClass* valueError = msExceptionTypeOf(L, MS_EXC_VALUE_ERROR);
struct MsClass* exception = msExceptionTypeOf(L, MS_EXC_EXCEPTION);
MS_ASSERT_TRUE(msExceptionClassIsA(valueError, exception));
struct MsObject* object = msExceptionNew(L, valueError, msHeapNil(&L->heap));
MS_ASSERT_TRUE(msExceptionFromObject(L, object) == (struct MsException*)object);
MS_ASSERT_EQ(MS_TYPE_INSTANCE, msObjectTag(object));
```

Add GC tests with exception cycles through `__context__` and traceback lists, proving live objects survive a collection and unreachable cycles are reclaimed. Add C API tests asserting `msRaiseTypeError(L, "bad %d", 3)` produces an exception whose string is `TypeError: bad 3` and `msErrorGet` still clears the error.

- [x] **Step 2: Run focused tests and verify red failures**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc|c_api)" --output-on-failure
```

Expected: compilation fails on missing exception APIs.

- [x] **Step 3: Add the public-internal exception interface and hierarchy**

Define all 28 IDs in the task-document order and these core interfaces:

```c
MsResult msExceptionInitTypes(MsState* L);
struct MsClass* msExceptionTypeOf(MsState* L, MsExceptionId id);
struct MsException* msExceptionFromObject(MsState* L, struct MsObject* object);
struct MsObject* msExceptionNew(MsState* L, struct MsClass* klass, struct MsObject* message);
bool msExceptionClassIsA(const struct MsClass* klass, const struct MsClass* parent);
bool msExceptionIsA(MsState* L, struct MsObject* object, struct MsClass* klass);
MsResult msExceptionInstantiate(MsState* L, struct MsClass* klass,
    const struct MsCallArgs* args, struct MsObject** out);
struct MsObject* msExceptionStr(MsState* L, struct MsException* exception);
```

Use a topological static `{id, name, parentId}` table. Add `struct MsClass* base` to `MsClass`, mark it in class traversal, and add `struct MsClass* exceptionTypes[MS_EXC_COUNT]` to `MsState`. Initialize all types after heap initialization and before scripts or builtins can run; root partially initialized classes across allocations and leave a valid closed-state error on OOM.

- [x] **Step 4: Implement extended instance storage and attribute behavior**

Use the design's `MsException` layout with `MsInstance` first. Allocate with `MS_TYPE_INSTANCE`, initialize the base attrs table, set `klass`, and initialize all four fields to nil. `msExceptionFromObject` must first verify the tag and exception base chain before casting.

Route instance get/set/delete/has operations through exception helpers for `message`, `__cause__`, `__context__`, and `traceback`; delegate all other names to existing tables. Enforce string/nil messages except int for SystemExit, and exception/nil chain fields. Extend object traversal and size accounting for the four fields without dropping ordinary attrs or klass.

Delegate exception conversion from `msObjectStr` to `msExceptionStr`. Update public raise helpers to construct the matching builtin exception, preserving `MS_ERROR_OOM` if allocation fails and preserving syntax-error strings.

- [x] **Step 5: Wire exception-class calls and run object/script tests**

In both VM class-call paths, detect an exception class before generic user-class instantiation and call `msExceptionInstantiate`; reject keywords and arity greater than one. Run:

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc|c_api)" --output-on-failure
python run_tests.py --filter "exception/hierarchy.ms"
```

Expected: C tests and hierarchy visibility pass. Constructor/str assertions added to `try_except_basic.ms` still stop at unimplemented try compilation and are verified in Task 5.

- [x] **Step 6: Commit the exception object model**

```bash
git add CMakeLists.txt src/object src/vm/ms_state* src/api/ms_state.c src/api/ms_error.c src/gc/ms_gc.c tests/c
git commit -m "✨ feat(object): add builtin exception hierarchy"
```

### Task 4: Implement explicit raise and VM frame unwinding

**Files:**
- Modify: `src/vm/ms_vm.c`, `src/vm/ms_vm.h`, `src/compiler/ms_compiler.c`
- Test: `tests/ms/exception/raise_forms.ms`, `tests/c/test_vm.c`

- [x] **Step 1: Add focused failing raise tests**

Add a C VM fixture compiling a Proto with a hidden local containing an exception and `MS_OP_RAISE`, then assert `MS_ERROR_RUNTIME` and a `ValueError` in `MsState.error`. Add a nested-call test proving frames above the current `msVmRun` stop boundary remain intact. Keep `raise_forms.ms` as the script-level red test.

- [x] **Step 2: Run tests and confirm the missing unwind path**

```bash
cmake --build build
python run_tests.py --filter "exception/raise_forms.ms"
```

Expected: compiler rejects `MS_AST_RAISE`; the new C test does not compile until the VM interface is added.

- [x] **Step 3: Implement raise validation, traceback hook, and unwinding**

Add these interfaces:

```c
MsResult msVmRaise(MsState* L, struct MsCoroutine* co, struct MsObject* value);
MsResult msVmRaiseFmt(MsState* L, struct MsCoroutine* co, MsExceptionId id, const char* fmt, ...);
```

Use an internal `msVmRaiseAt(L, co, stopAt, value, reraise)` so nested VM entries do not pop caller-owned frames. Ordinary raise validates/instantiates, applies chaining and traceback hooks, then unwinds; reraise skips those first steps. Before looking for a handler, restore `stackTop` to `frame->baseIndex + frame->proto->localCount`.

Implement table lookup with exact `[pcStart, pcEnd)` containment, smallest-range priority, and stable order. On a handler, store `excSlot`; on a finally-only entry, store `pendingSlot`; set `frame->pc`, clear the transient state error without dropping the rooted slot value, and resume. With no entry, close upvalues and pop the frame. At `stopAt`, retain the exception in `L->error` and return runtime failure.

Implement `MS_OP_RAISE` and `MS_OP_RERAISE` with slot bounds checks. Replace the dispatch loop's unconditional runtime `msVmDiscardFrames` with propagation through `msVmRaiseAt`; OOM and syntax failures retain their old behavior.

- [x] **Step 4: Compile raise statements and run focused tests**

For ordinary `raise`, compile the expression into a hidden local and emit `MS_OP_RAISE`. For `raise ... from`, evaluate the exception and cause, validate/set `__cause__` through existing attribute operations, then store the exception in the raise slot. Ensure every expression temporary is removed from the compiler's tracked stack depth.

Run:

```bash
cmake --build build
ctest --test-dir build -R "test_vm" --output-on-failure
python run_tests.py --filter "exception/raise_forms.ms"
```

Expected: valid raise forms reach top-level runtime errors; nested invalid forms remain red until except dispatch lands in Task 5. The C frame-boundary test passes.

- [x] **Step 5: Commit raise and unwinding**

```bash
git add src/vm/ms_vm.* src/compiler/ms_compiler.c tests/c/test_vm.c
git commit -m "✨ feat(vm): add raise and frame unwinding"
```

### Task 5: Compile ordered except dispatch and matching

**Files:**
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`
- Test: `tests/ms/exception/try_except_basic.ms`, `except_matching.ms`, `raise_forms.ms`, `hierarchy.ms`

- [x] **Step 1: Run the focused scripts and record their current failures**

```bash
python run_tests.py --filter "exception/try_except_basic.ms"
python run_tests.py --filter "exception/except_matching.ms"
```

Expected: `MS_AST_TRY` remains unimplemented.

- [x] **Step 2: Add compiler try contexts and table emission**

Extend `MsFuncCtx` with a growable try-context stack. Each context stores the AST node, start/end pcs, handler/finally pcs, exception and pending slots, exit patch list, and a disabled flag for finally compilation. Push before compiling the try body and pop only after all copies and entries are emitted.

For try without finally, emit one entry:

```c
struct MsTryBlock entry = {
  .pcStart = (uint32_t)tryStart,
  .pcEnd = (uint32_t)tryEnd,
  .handlerPc = (uint32_t)handlerPc,
  .finallyPc = MS_PROTO_PC_NONE,
  .excSlot = (uint16_t)excSlot,
  .pendingSlot = MS_NO_SLOT,
};
```

Insert nested entries before enclosing entries. Emit no setup/pop instruction.

- [x] **Step 3: Implement matching and clause bodies**

Compile each type expression into a hidden local. Bare except loads `msExceptionTypeOf(c->state, MS_EXC_EXCEPTION)` as a compiler constant, independent of global shadowing. Emit:

```c
msCompilerEmitABC(c, MS_OP_EXCEPTION_MATCH, (uint8_t)excSlot, (uint16_t)typeSlot, 1);
int next = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
```

For a parenthesized multi-type expression, generate one match chain per member and jump to the same body on the first true result. Bind `as` in the clause scope from `excSlot`. At no-match, emit `MS_OP_RERAISE excSlot`. Patch matched-body exits to after-try.

Implement `MS_OP_EXCEPTION_MATCH` by validating both slots, rejecting non-exception classes with `TypeError`, and pushing `msHeapBool`. Never retain raw frame pointers across an allocating error-creation call.

- [x] **Step 4: Run focused green and regression tests**

```bash
cmake --build build
python run_tests.py --filter "exception/try_except_basic.ms"
python run_tests.py --filter "exception/except_matching.ms"
python run_tests.py --filter "exception/raise_forms.ms"
python run_tests.py --filter "exception/hierarchy.ms"
ctest --test-dir build --output-on-failure
```

Expected: the four focused scripts pass; the aggregate CTest's only new script failures are finally/chaining/traceback/runtime-error/SystemExit features not yet implemented. All pre-existing scripts retain their behavior except intended error-object formatting differences already covered by compatibility tests.

- [x] **Step 5: Commit except dispatch**

```bash
git add src/compiler/ms_compiler.c src/vm/ms_vm.c
git commit -m "✨ feat(compiler): compile ordered except handlers"
```

### Task 6: Implement normal and exceptional finally paths

**Files:**
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`
- Test: `tests/ms/exception/finally.ms`, `propagation.ms`, `try_except_basic.ms`

- [x] **Step 1: Isolate normal/exception finally cases in failing scripts**

Run:

```bash
python run_tests.py --filter "exception/finally.ms"
python run_tests.py --filter "exception/propagation.ms"
```

Expected: try/finally compilation is absent. During implementation, temporarily run focused fixtures with control-flow-only functions commented only in a local command-line snippet, never by editing or weakening committed fixtures.

- [x] **Step 2: Emit normal and exceptional copies outside protected ranges**

Add a shared `msCompilerCompileFinallyCopy(c, context, kind)` that compiles the same AST body with the current context disabled. Place the try normal copy after `pcEnd`, each handler normal copy after `handlerEnd`, and the exceptional copy at `finallyPc` outside both ranges.

At exceptional-copy entry the VM has already stored pending. End the copy with:

```c
msCompilerEmitABC(c, MS_OP_RERAISE, (uint8_t)context->pendingSlot, 0, 0);
```

For no-match except with finally, emit `MS_OP_MOVE pendingSlot, excSlot` before jumping to `finallyPc`. For try/finally without except, use `handlerPc = MS_PROTO_PC_NONE`.

- [x] **Step 3: Add handler coverage and deterministic nested entries**

When except and finally coexist, add a second range covering dispatch and clause bodies:

```c
struct MsTryBlock handlerGuard = {
  .pcStart = (uint32_t)handlerPc,
  .pcEnd = (uint32_t)handlerEnd,
  .handlerPc = MS_PROTO_PC_NONE,
  .finallyPc = (uint32_t)finallyPc,
  .excSlot = (uint16_t)excSlot,
  .pendingSlot = (uint16_t)pendingSlot,
};
```

Do not include any finally copy in either range. Ensure re-raise begins at a pc outside the range just executed so nested finally blocks run once, inner to outer.

- [x] **Step 4: Run normal/exception propagation and regression tests**

```bash
cmake --build build
python run_tests.py --filter "exception/propagation.ms"
python run_tests.py --filter "exception/try_except_basic.ms"
python run_tests.py --filter "exception/finally.ms"
```

Expected: propagation and basic pass. `finally.ms` may still fail only at return/break/continue/tail-call cases; normal, handled, unhandled, nested, and raise-override traces must be correct before proceeding.

- [x] **Step 5: Commit exceptional finally support**

```bash
git add src/compiler/ms_compiler.c src/vm/ms_vm.c
git commit -m "✨ feat(compiler): preserve exceptional finally paths"
```

### Task 7: Preserve control flow across finally

**Files:**
- Modify: `src/compiler/ms_compiler.c`
- Test: `tests/ms/exception/finally.ms`, `tests/ms/closures/*.ms`, `tests/ms/functions/*.ms`

- [x] **Step 1: Add exact control-flow assertions and verify red**

Ensure `finally.ms` asserts the complete trace for:

```ms
func loopPaths() {
    trace := []
    for i := 0; i < 3; i++ {
        try {
            if i == 0 {
                continue
            }
            if i == 2 {
                break
            }
        } finally {
            trace.append(i)
        }
    }
    return trace
}
assert(loopPaths() == [0, 1, 2])
```

Also include return inside nested finally, multiple returns, and a tail call whose result is saved before outer finally. Run the fixture and confirm at least one control-flow case fails before changing the compiler.

- [x] **Step 2: Add out-of-line control-flow trampolines**

Before emitting return/break/continue, enumerate active try contexts from innermost to outermost and include only those with finally. Save return values in dedicated hidden locals, emit a jump to a newly registered out-of-line trampoline, and compile each trampoline after leaving its own protected range.

A return trampoline restores saved values in original order and emits the ordinary return/tail-return only after all crossed finally copies. A break/continue trampoline closes upvalues to the existing loop scope target and emits the original back edge or patch-list jump. Compiling a finally copy disables only its own context, so return inside finally overrides the saved completion and still crosses outer finally contexts.

- [x] **Step 3: Verify stack depth, slot ownership, and closure behavior**

For every trampoline assert compiler stack depth before and after the copy. Use per-exit hidden return slots so sibling copies cannot overwrite each other. Confirm captured locals are closed exactly once by the original return/break/continue path, not by finally copies.

Run:

```bash
cmake --build build
python run_tests.py --filter "exception/finally.ms"
python run_tests.py --filter "exception/propagation.ms"
python run_tests.py --filter "closures/*.ms"
python run_tests.py --filter "functions/*.ms"
```

Expected: all selected tests pass, including nested override order and closed upvalues.

- [x] **Step 4: Commit control-flow finally support**

```bash
git add src/compiler/ms_compiler.c tests/ms/exception/finally.ms
git commit -m "✨ feat(compiler): run finally before control flow exits"
```

### Task 8: Add chaining, traceback, uncaught output, and SystemExit

**Files:**
- Modify: `src/object/ms_exception.c`, `src/object/ms_exception.h`, `src/vm/ms_vm.c`
- Modify: `src/cli/main.c`, `src/cli/ms_repl.c`
- Test: `tests/ms/exception/chaining.ms`, `traceback.ms`, `uncaught_*.ms`, `system_exit_*.ms`, `repl_*.ms`

- [x] **Step 1: Run focused tests and confirm missing behavior**

```bash
python run_tests.py --filter "exception/chaining.ms"
python run_tests.py --filter "exception/traceback.ms"
python run_tests.py --filter "exception/uncaught_top.ms"
python run_tests.py --filter "exception/system_exit_*.ms"
```

Expected: chaining is incomplete, traceback is nil, and top-level/SystemExit formatting is not compliant.

- [x] **Step 2: Implement implicit and explicit chaining**

During ordinary first raise, find the innermost active handler-coverage entry with `excSlot != MS_NO_SLOT`. If the active exception differs from the new exception and cause is nil, set context to the active exception. Skip this for explicit-from raises and instances that already have traceback. `MS_OP_RERAISE` never changes either link.

Store cause/context as strong GC references. Validate explicit from before the ordinary raise. Add cycle detection to uncaught chain traversal using a small dynamically allocated identity array with overflow-checked growth.

- [x] **Step 3: Capture structured traceback before unwinding**

Implement:

```c
MsResult msExceptionCaptureTraceback(MsState* L, struct MsCoroutine* co,
    struct MsException* exception);
```

Return immediately for non-nil traceback. Otherwise allocate and root a list, then iterate frames from `co->frameCount - 1` to zero. Use `msProtoLineAt(frame->proto, frame->pc - 1)`, proto source file, and proto name; substitute `<module>` for the top-level name. Build each dict with rooted keys and values, append in inner-to-outer order, and assign the completed list to `exception->traceback` before removing its temporary root. Any OOM leaves `MS_ERROR_OOM` and does not substitute another exception.

- [x] **Step 4: Format uncaught exceptions and implement SystemExit**

Implement `msExceptionPrintUncaught(MsState*, MsObject*, FILE*)` with traceback and cause/context prefixes. Update CLI error reporting to use it instead of treating the error as a plain string. Update REPL to print ordinary uncaught exceptions, clear the error, and continue.

Add a CLI helper that recognizes SystemExit in `MsState.error`: nil returns 0, int returns its process exit value, string writes the message and returns 1. Apply it in script, `-e`, and REPL paths without printing traceback. Other runtime exceptions return 1; syntax and OOM retain 2 and 3.

- [x] **Step 5: Run all chaining/process tests and regressions**

```bash
cmake --build build
python run_tests.py --filter "exception/chaining.ms"
python run_tests.py --filter "exception/traceback.ms"
python run_tests.py --filter "exception/uncaught_*.ms"
python run_tests.py --filter "exception/system_exit_*.ms"
python run_tests.py --filter "exception/repl_*.ms"
python run_tests.py --filter "cli/repl_*.ms"
```

Expected: all selected tests pass; traceback has stable line/function data and re-raise identity; no SystemExit case prints traceback.

- [x] **Step 6: Commit diagnostics and chaining**

```bash
git add src/object/ms_exception.* src/vm/ms_vm.c src/cli tests/ms/exception
git commit -m "✨ feat(vm): add exception chains and traceback"
```

### Task 9: Convert existing runtime failures to catchable script exceptions

**Files:**
- Modify: `src/vm/ms_vm.c`, `src/vm/ms_builtin.c`, `src/object/ms_class.c`, `src/object/ms_dict.c`, `src/object/ms_list.c`, `src/object/ms_operator.c`
- Modify: `src/api/ms_error.c`, `src/cli/ms_repl.c`
- Test: `tests/ms/exception/runtime_errors.ms`, existing error fixtures, `tests/c/test_c_api.c`

- [x] **Step 1: Run runtime-error acceptance and inventory old failures**

```bash
python run_tests.py --filter "exception/runtime_errors.ms"
```

Expected: explicit raises work, but one or more divide/type/name/assert/recursion cases bypass handlers or have the wrong class. Inventory all `msRaise*` call sites in the listed files and map prefix-bearing legacy messages to stable exception IDs.

- [x] **Step 2: Route direct VM failures through typed raise helpers**

Use `msVmRaiseFmt` for division by zero, undefined names, invalid types/calls, and recursion. For deep call failures that happen before a new frame exists, unwind from the actual current frame. For binary operations, leave operands rooted until exception construction completes.

At C-function and container-operation return boundaries, if `L->error` already contains an exception, pass it to `msVmRaiseAt` rather than wrapping its formatted text. Remove location-prefix wrapping from script exceptions; traceback owns source locations. Avoid double capture when an exception crosses nested VM entries.

- [x] **Step 3: Update legacy public raise helpers and error compatibility**

Map helper functions as follows:

```c
msRaiseTypeError      -> MS_EXC_TYPE_ERROR
msRaiseValueError     -> MS_EXC_VALUE_ERROR
msRaiseRuntimeError   -> msExceptionIdFromLegacyMessage(...)
msRaiseAssertionError -> MS_EXC_ASSERTION_ERROR
msRaiseOSError        -> MS_EXC_OS_ERROR
```

`msExceptionIdFromLegacyMessage` recognizes existing `NameError`, `IndexError`, `KeyError`, `AttributeError`, `RecursionError`, `ZeroDivisionError`, and `RuntimeError` prefixes, strips exactly that prefix from the stored message, and defaults unprefixed runtime failures to `RuntimeError`. Preserve full OS error text. Public `msRaise` accepts an existing exception object; invalid objects become TypeError.

- [x] **Step 4: Run all error and regression suites**

```bash
cmake --build build
python run_tests.py --filter "exception/runtime_errors.ms"
python run_tests.py --filter "builtin/*.ms"
python run_tests.py --filter "containers/*.ms"
python run_tests.py --filter "class/*.ms"
python run_tests.py --filter "functions/*.ms"
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: every task 23 exception fixture and every pre-existing test passes. Update old expected stderr only where structured traceback intentionally replaces a one-line location-prefixed runtime message; do not change expected exit classes or suppress diagnostics.

- [x] **Step 5: Commit runtime-error integration**

```bash
git add src/vm src/object src/api/ms_error.c src/cli/ms_repl.c tests
git commit -m "✨ feat(vm): expose runtime failures as script exceptions"
```

### Task 10: Review, full verification, completion records, and merge

**Files:**
- Modify: `docs/tasks/23-exceptions.md`, `docs/tasks/README.md`, this plan
- Test: all configurations and hygiene checks

- [x] **Step 1: Audit every acceptance requirement against code and fixtures**

Check all 28 classes and parent links, no runtime setup/pop instructions, complete Proto entries, ordered/multi/bare except, four raise forms, explicit/implicit links, traceback identity, every finally path and override, SystemExit, REPL recovery, catchable runtime errors, C API compatibility, and GC roots. Confirm no task 25/26/42/43 functionality leaked into the change.

Run `git diff fade9a4 --stat` and inspect the complete diff. Invoke the requesting-code-review workflow, then the code-simplify workflow after findings stabilize. Any in-scope defect gets a failing regression first and a focused fix commit.

- [x] **Step 2: Run static Debug verification**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
```

Expected: all CTests and all scripts, including task 23 fixtures, pass. Record exact counts.

- [x] **Step 3: Run static Release verification**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
```

Expected: the same CTest and script counts pass.

- [x] **Step 4: Run shared Debug verification**

```bash
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
```

Expected: the same CTest and script counts pass with shared-library symbol exports intact.

- [x] **Step 5: Run header, formatting, artifact, and workspace checks**

From `build/`, compile a probe that includes only `object/ms_exception.h` using MSVC `/W4 /WX`, with `/Fo` and `/Fd` paths below `build/`; remove only the temporary probe source/object afterward. Then run from the Worktree root:

```bash
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: standalone header compilation succeeds, no artifacts exist outside `build/`, no whitespace errors occur, and only intended source/document changes are untracked or modified before committing records.

- [x] **Step 6: Update and commit completion records**

Mark task 23 and its acceptance boxes complete only after the preceding checks pass. Record actual test counts, commits, platform, and unverified Linux/macOS/ASAN in this plan and the task document. Update `docs/tasks/README.md` task 23 to ✅.

```bash
git add docs/tasks docs/superpowers/plans/2026-11-29-task-23-exceptions.md
git commit -m "📝 docs(vm): complete task 23"
```

- [ ] **Step 7: Merge into main and verify the delivered result**

From `C:/Workspace/Repositories/mslang-cc`, confirm the main Worktree is clean and still on `main`, then run:

```bash
git merge --no-ff task-23-exceptions -m "🔧 chore(vm): merge task 23"
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
python tools/check_build_artifacts.py .
git diff --check
```

Expected: post-merge main passes the same Debug CTest/script counts and hygiene checks. Do not push to a remote.

- [ ] **Step 8: Remove the task Worktree and development branch**

After post-merge verification succeeds:

```bash
git worktree remove .worktrees/task-23-exceptions
git branch -d task-23-exceptions
git worktree list
git branch --list task-23-exceptions
git status --short --branch
```

Expected: the task Worktree and branch are gone, main remains checked out in the primary Worktree, and the primary Worktree is clean. Do not delete any unrelated branch or Worktree.
