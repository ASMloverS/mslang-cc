# Task 13 Functions and Calls Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [x]`) syntax for tracking.

**Goal:** Deliver first-class MS functions and lambdas with defaults, positional and keyword binding, variadic packing, multiple returns, tail calls, and the specified diagnostics.

**Architecture:** Extend the existing compiler, `MsProto`, `MsFunction`, and VM rather than adding a parallel object or call system. Bind arguments into coroutine-owned scratch slots before writing a frame window; reuse the same path for ordinary and tail calls and preserve the existing C-function keyword convention.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3 script driver, mslang script tests.

**Design:** `docs/superpowers/specs/2026-11-10-task-13-functions-calls-design.md`

**Worktree:** `.worktrees/task-13-functions-calls`; branch `feat/task-13-functions-calls`.

---

## File map

- Modify `src/vm/ms_proto.h` and `src/vm/ms_proto.c`: own and release normal-parameter name arrays and `defaultCount` metadata.
- Modify `src/vm/ms_function.h` and `src/vm/ms_function.c`: defaults ownership, callable checks, `MsCallArgs`, and argument binding.
- Modify `src/object/ms_object.c`: release function defaults storage from the function-object destruction path.
- Modify `src/vm/ms_vm.h` and `src/vm/ms_vm.c`: coroutine scratch storage, MAKE/CALL_KW/TAIL_CALL dispatch, frame setup and teardown, and C keyword calls.
- Modify `src/compiler/ms_compiler.c`: parameter metadata, definition-site defaults, keyword name tables, multiple returns, and tail-call emission.
- Modify `src/parser/ms_parser.c` and `tests/c/test_parser.c`: supplementary E313 required-after-default diagnostic and parser regression coverage.
- Modify `tests/c/test_proto.c`, `tests/c/test_compiler.c`, and `tests/c/test_vm.c`: metadata, instruction-shape, object ownership, binding, malformed-input, and OOM regression coverage.
- Create `tests/ms/functions/`: task 13 positive scripts and `.out`/`.exit`/`.err` companions.
- Modify `docs/tasks/13-functions-calls.md` and `docs/tasks/README.md`: record verified completion and any platform limits.
- Modify `docs/superpowers/plans/2026-11-10-task-13-functions-calls.md`: mark executed steps and record deviations.

Run commands from the worktree root. The clean baseline is 14/14 Debug CTests and 66/66 scripts. All build output stays under `build/`; this checkout uses Ninja single-configuration builds, with Debug in `build/` and Release in `build/release/`.

### Task 1: Materialize function objects and run basic calls

**Files:**
- Create: `tests/ms/functions/call_basic.ms`
- Create: `tests/ms/functions/lambda.ms`
- Create: `tests/ms/functions/err_not_callable.ms`, `.exit`, `.err`
- Create: `tests/ms/functions/err_async_call.ms`, `.exit`, `.err`
- Modify: `src/vm/ms_proto.h`, `src/vm/ms_proto.c`
- Modify: `src/vm/ms_function.h`, `src/vm/ms_function.c`
- Modify: `src/object/ms_object.c`
- Modify: `src/vm/ms_vm.c`
- Test: `tests/c/test_proto.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write the basic-call, lambda, and callable-error fixtures**

Create `call_basic.ms`:

```ms
func add(first, second) {
    return first + second
}

func noReturn() {
    pass
}

func apply(function, value) {
    return function(value)
}

func double(value) {
    return value * 2
}

func returnFunction() {
    return double
}

func factorial(value) {
    if value <= 1 {
        return 1
    }
    return value * factorial(value - 1)
}

assert(add(1, 2) == 3)
assert(noReturn() is nil)
alias := add
assert(alias(3, 4) == 7)
assert(apply(double, 21) == 42)
assert(add(double(3), 4) == 10)
assert(returnFunction()(5) == 10)
assert(factorial(6) == 720)
print("call basic ok")
```

Create `lambda.ms`:

```ms
func apply(function, value) {
    return function(value)
}

identity := lambda: 42
double := lambda value: value * 2
choose := lambda value: value + 1 if value > 0 else value - 1
assert(identity() == 42)
assert(double(21) == 42)
assert(apply(lambda value: value + 5, 37) == 42)
assert(choose(1) == 2)
assert(choose(-1) == -2)
print("lambda ok")
```

`err_not_callable.ms` contains `value := 1` then `value()`; its `.exit` contains `1` and `.err` contains `TypeError: 'int' object is not callable`. `err_async_call.ms` contains a multiline `async func wait() { pass }` followed by `wait()`; its `.exit` contains `1` and `.err` contains `RuntimeError: async call requires the scheduler (v0.3)`.

- [x] **Step 2: Verify the new behavior is red**

Run:

```bash
python run_tests.py --filter 'functions/call_basic.ms'
python run_tests.py --filter 'functions/lambda.ms'
python run_tests.py --filter 'functions/err_not_callable.ms'
python run_tests.py --filter 'functions/err_async_call.ms'
```

Expected: positive calls fail at `MAKE_FUNCTION`/`MAKE_LAMBDA`; the non-callable message lacks the type; the async message lacks `RuntimeError:` and `(v0.3)`.

- [x] **Step 3: Add Proto and function-object ownership**

Append these fields to the existing structures, without changing existing field meanings:

```c
// MsProto
struct MsString** paramNames;
int defaultCount;

// MsFunction
struct MsObject** defaults;
int defaultsLen;
```

Free `proto->paramNames` in `msProtoReleaseContents`; initialize defaults to `NULL`/0 in `msNewFunction`. Add these interfaces and release defaults storage from the existing function-object storage-release path:

```c
void msFunctionAttachDefaults(struct MsFunction* fn, struct MsObject** defaults, int defaultsLen);
bool msFunctionIsCallable(const struct MsObject* obj);
```

`msFunctionAttachDefaults` asserts `fn`, nonnegative length, matching `fn->proto->defaultCount`, and a non-NULL array when length is nonzero, then transfers ownership exactly once. `msFunctionIsCallable` returns false for NULL and true only for `MS_TYPE_FUNCTION` and `MS_TYPE_C_FUNCTION`.

- [x] **Step 4: Implement MAKE dispatch and precise basic-call errors**

Add shared MAKE handling for `MS_OP_MAKE_FUNCTION` and `MS_OP_MAKE_LAMBDA`: fetch a child Proto with `msProtoConstProto`, pop `defaultCount` values into an owned array, call `msNewFunction`, attach defaults, and push the object. Keep the function object in a stack slot before any subsequent allocation. Reject a non-Proto constant, invalid default count, and stack underflow through `msVmErrorAt`.

For a non-callable object, use its heap type name:

```c
const struct MsString* typeName = msHeapType(&L->heap, msObjectTag(callable))->name;
msRaiseTypeError(L, "'%s' object is not callable", msStringData(typeName));
result = msVmPropagatedErrorAt(L, frame);
```

For async functions, raise `RuntimeError: async call requires the scheduler (v0.3)` through the existing state error API and wrap it at the call site.

- [x] **Step 5: Extend C ownership tests and verify Task 1**

Add assertions that builder initialization sets `paramNames == NULL` and `defaultCount == 0`, that build transfers a non-NULL name array, and that free releases it. Extend `vm.functionObjects` to assert empty defaults and callable checks. Update the release-only unsupported-opcode list so MAKE is no longer expected to fail.

Run:

```bash
cmake --build build
python run_tests.py --filter 'functions/call_basic.ms'
python run_tests.py --filter 'functions/lambda.ms'
python run_tests.py --filter 'functions/err_not_callable.ms'
python run_tests.py --filter 'functions/err_async_call.ms'
ctest --test-dir build --output-on-failure
```

Expected: selected scripts and all 14 CTests pass.

- [x] **Step 6: Commit basic function execution**

```bash
git add src/vm src/object/ms_object.c tests/c/test_proto.c tests/c/test_vm.c tests/ms/functions
git commit -m '✨ feat(vm): execute functions and lambdas'
```

### Task 2: Compile and bind default parameters

**Files:**
- Create: `tests/ms/functions/default_args.ms`
- Create: `tests/ms/functions/err_default_order.ms`, `.exit`, `.err`
- Create: `tests/ms/functions/err_missing_arg.ms`, `.exit`, `.err`
- Modify: `src/compiler/ms_compiler.c`
- Modify: `src/parser/ms_parser.c`
- Modify: `src/vm/ms_function.h`, `src/vm/ms_function.c`
- Modify: `src/vm/ms_vm.h`, `src/vm/ms_vm.c`
- Test: `tests/c/test_compiler.c`, `tests/c/test_parser.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write default-argument fixtures**

Create `default_args.ms`:

```ms
DEFAULT_EVALUATIONS := 0

// nextDefault mutates module state solely to verify definition-time evaluation.
func nextDefault() {
    global DEFAULT_EVALUATIONS
    DEFAULT_EVALUATIONS += 1
    return DEFAULT_EVALUATIONS
}

func greet(name, greeting = "hello") {
    return greeting + ", " + name
}

func counted(value = nextDefault()) {
    return value
}

func shared(items = []) {
    return items
}

assert(DEFAULT_EVALUATIONS == 1)
assert(greet("Bob") == "hello, Bob")
assert(greet("Bob", "hi") == "hi, Bob")
assert(greet("Bob", greeting = "welcome") == "welcome, Bob")
assert(counted() == 1)
assert(counted() == 1)
assert(counted(9) == 9)
assert(DEFAULT_EVALUATIONS == 1)
assert(shared() is shared())
print("default args ok")
```

The final identity assertion deliberately verifies the task-required shared mutable default without using list mutation, which belongs to task 16. `err_default_order.ms` declares `func invalid(first = 1, second) { pass }`; its `.exit` contains `2` and `.err` contains `error E3` plus `default`. `err_missing_arg.ms` declares `func add(first, second) { return first + second }` and calls `add(1)`; its `.exit` contains `1` and `.err` contains `TypeError: add() missing required positional argument 'second'`.

- [x] **Step 2: Verify defaults fail before implementation**

Run:

```bash
python run_tests.py --filter 'functions/default_args.ms'
python run_tests.py --filter 'functions/err_default_order.ms'
python run_tests.py --filter 'functions/err_missing_arg.ms'
```

Expected: the positive script is rejected as task 13 unsupported syntax; default order is not yet diagnosed correctly; missing arguments still use the old generic mismatch error.

- [x] **Step 3: Emit parameter metadata and definition-site defaults**

Replace `msCompilerValidateParams` with validation that counts ordinary, variadic, and keyword parameters, rejects a required ordinary parameter after a defaulted one, and enforces the 256-slot limit. Allocate `builder.proto.paramNames` with `msAlloc` for the ordinary count, populate each entry with `msCompilerNameFromSlice`, and leave cleanup to Proto ownership.

Declare locals in source parameter order. Set `paramCount` to ordinary count, `defaultCount` to trailing defaults, and `hasVarArgs`/`hasKwArgs` from `MsParamKind`. In `msCompilerCompileFunction`, build the child first, add it to the parent, then compile each default expression in the outer context before emitting MAKE. Change the MAKE stack delta to `1 - child->defaultCount`.

Add compiler assertions that ordinary parameter names and counts match the AST, default expressions occur in the parent Proto before MAKE, and nested function loop/scope cleanup remains structured on sticky errors.

- [x] **Step 4: Add the shared argument view and scratch storage**

Add this public-internal interface in `ms_function.h`:

```c
struct MsCallArgs {
  struct MsObject** pos;
  int posLen;
  struct MsString** kwNames;
  struct MsObject** kwValues;
  int kwLen;
};

MsResult msFunctionBindArgs(MsState* L, struct MsFunction* fn,
    const struct MsCallArgs* args, struct MsObject** slots);
```

Add scratch fields to `MsCoroutine` and release them in `msCoroutineDestroy`:

```c
struct MsObject** scratch;
int scratchCap;
```

Add a VM helper that grows scratch with `msRealloc`, checks `INT_MAX`/`SIZE_MAX`, and never leaves an old pointer dangling. For Task 2, `msFunctionBindArgs` handles positional values, defaults, and missing/too-many errors; keyword and variadic branches are completed in Tasks 3 and 4 rather than silently accepting them.

Refactor `msVmPushFrameAt` so MS calls bind into scratch before stack/frame growth, then write exactly `paramCount + hasVarArgs + hasKwArgs` slots and nil-fill the rest. Preserve alias relocation for the public `msVmPushFrame`/`msCallProto` path. Use the specified TypeError text with `proto->name`.

- [x] **Step 5: Verify defaults and regressions**

Run:

```bash
cmake --build build
python run_tests.py --filter 'functions/default_args.ms'
python run_tests.py --filter 'functions/err_default_order.ms'
python run_tests.py --filter 'functions/err_missing_arg.ms'
python run_tests.py --filter 'functions/*.ms'
ctest --test-dir build --output-on-failure
```

Expected: all function scripts and CTests pass; the default expression runs once at definition and omitted defaults retain object identity.

- [x] **Step 6: Commit default parameters**

```bash
git add src/compiler/ms_compiler.c src/parser/ms_parser.c src/vm tests/c/test_compiler.c tests/c/test_parser.c tests/c/test_vm.c tests/ms/functions
git commit -m '✨ feat(functions): bind default parameters'
```

### Task 3: Pack varargs and complete positional diagnostics

**Files:**
- Create: `tests/ms/functions/varargs.ms`
- Create: `tests/ms/functions/err_too_many_args.ms`, `.exit`, `.err`
- Create: `tests/ms/functions/err_recursion.ms`, `.exit`, `.err`
- Modify: `src/vm/ms_function.c`, `src/vm/ms_vm.c`
- Test: `tests/c/test_vm.c`

- [x] **Step 1: Write variadic and recursion fixtures**

Create `varargs.ms`:

```ms
func collect(*items) {
    return items
}

func mixed(first, *rest) {
    assert(first == 1)
    return rest
}

empty := collect()
assert(len(empty) == 0)
single := collect(10)
assert(len(single) == 1)
assert(str(single) == "[10]")
multiple := collect(10, 20, 30)
assert(len(multiple) == 3)
assert(str(multiple) == "[10, 20, 30]")
rest := mixed(1, 2, 3)
assert(len(rest) == 2)
assert(str(rest) == "[2, 3]")
assert(len(mixed(1)) == 0)
print("varargs ok")
```

`err_too_many_args.ms` declares `func add(first, second) { return first + second }` and calls `add(1, 2, 3)`; `.exit` is `1`, `.err` is `TypeError: add() takes at most 2 positional argument(s) (3 given)`. `err_recursion.ms` declares a multiline `func recurse() { return recurse() + 1 }` and calls it; `.exit` is `1`, `.err` is `RecursionError: maximum recursion depth exceeded`.

- [x] **Step 2: Verify the new fixtures are red**

Run:

```bash
python run_tests.py --filter 'functions/varargs.ms'
python run_tests.py --filter 'functions/err_too_many_args.ms'
python run_tests.py --filter 'functions/err_recursion.ms'
```

Expected: variadic calls are unsupported, too-many arguments use the old generic mismatch, recursion uses `call stack overflow`.

- [x] **Step 3: Pack surplus positionals and align recursion errors**

In `msFunctionBindArgs`, copy `min(posLen, paramCount)` positionals and mark a fixed `bool filled[MS_SCOPE_MAX_LOCALS]` equivalent local constant of 256. If surplus is allowed, allocate `msNewList(L, surplus)` before writing it to its scratch slot, append each surplus object with `msListAppend`, and always produce an empty list when declared. Without varargs, raise the exact at-most TypeError.

Keep any newly allocated list reachable through scratch before subsequent allocation. Validate `localCount` against the complete parameter-slot count. When `co->frameCount >= MS_VM_FRAMES_MAX`, raise `RecursionError: maximum recursion depth exceeded` rather than the generic stack overflow.

- [x] **Step 4: Verify varargs, recursion, and C frame tests**

Update old C tests that explicitly expect `argument count mismatch`, `variadic calls not supported`, or `call stack overflow` to the new public behavior; retain malformed-layout tests with their original assertions. Add direct binding cases for empty and nonempty varargs and fail-after injection around list creation/append.

Run:

```bash
cmake --build build
python run_tests.py --filter 'functions/varargs.ms'
python run_tests.py --filter 'functions/err_too_many_args.ms'
python run_tests.py --filter 'functions/err_recursion.ms'
ctest --test-dir build --output-on-failure
```

Expected: all selected tests and the full C suite pass without live-allocation growth.

- [x] **Step 5: Commit positional binding completion**

```bash
git add src/vm tests/c/test_vm.c tests/ms/functions
git commit -m '✨ feat(functions): pack variadic arguments'
```

### Task 4: Compile CALL_KW, pack kwargs, and call C functions

**Files:**
- Create: `tests/ms/functions/keyword_args.ms`, `.out`
- Create: `tests/ms/functions/kwargs.ms`
- Create: `tests/ms/functions/err_dup_kwarg.ms`, `.exit`, `.err`
- Create: `tests/ms/functions/err_unknown_kwarg.ms`, `.exit`, `.err`
- Create: `tests/ms/functions/err_kw_dup_literal.ms`, `.exit`, `.err`
- Modify: `src/compiler/ms_compiler.c`
- Modify: `src/vm/ms_function.c`, `src/vm/ms_vm.c`
- Test: `tests/c/test_compiler.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write keyword and kwargs fixtures**

Create `keyword_args.ms`:

```ms
func format(first, second, separator = ":") {
    return first + separator + second
}

assert(format(second = "b", first = "a") == "a:b")
assert(format("a", separator = "-", second = "b") == "a-b")
print("a", "b", sep = ", ", end = "!\n")
print("keyword args ok")
```

`keyword_args.out` contains `a, b!` followed by `keyword args ok`, each on its own line. Create `kwargs.ms`:

```ms
func collect(**options) {
    return options
}

func combined(first, second = 2, *rest, **options) {
    assert(first == 1)
    assert(second == 2)
    assert(len(rest) == 2)
    assert(str(rest) == "[3, 4]")
    return options
}

empty := collect()
assert(len(empty) == 0)
options := collect(alpha = 1, beta = 2)
assert(len(options) == 2)
assert(str(options) == "{\"alpha\": 1, \"beta\": 2}")
combinedOptions := combined(1, 2, 3, 4, enabled = true)
assert(len(combinedOptions) == 1)
assert(str(combinedOptions) == "{\"enabled\": true}")
print("kwargs ok")
```

Create runtime negatives with multiline `func add(first, second) { return first + second }`: `err_dup_kwarg.ms` calls `add(1, first = 2, second = 3)` and expects `TypeError: add() got multiple values for argument 'first'`; `err_unknown_kwarg.ms` calls `add(1, 2, other = 3)` and expects `TypeError: add() got an unexpected keyword argument 'other'`. Both `.exit` files contain `1`. `err_kw_dup_literal.ms` calls `add(first = 1, first = 2, second = 3)`; its `.exit` contains `2` and `.err` contains `duplicate keyword argument`.

- [x] **Step 2: Verify keyword behavior is red**

Run:

```bash
python run_tests.py --filter 'functions/keyword_args.ms'
python run_tests.py --filter 'functions/kwargs.ms'
python run_tests.py --filter 'functions/err_*kwarg.ms'
python run_tests.py --filter 'functions/err_kw_dup_literal.ms'
```

Expected: keyword calls remain E307, kwargs remain unsupported, and literal duplicate detection is absent.

- [x] **Step 3: Emit keyword name tables and CALL_KW**

Refactor `msCompilerCompileCall` to count positional and keyword arguments separately. Reject more than 255 positional arguments with E312, reject duplicate keyword source slices before emitting a partial call, compile callee then all values in source order, and build a `MsList` constant of `MsString` names for keyword calls. Add the list with `msProtoAddConst`, then emit:

```c
msCompilerEmitABC(c, MS_OP_CALL_KW, (uint8_t)positionalCount,
    (uint16_t)nameTableIndex, -(positionalCount + keywordCount));
```

Keep plain `CALL` unchanged. Add C shape tests that inspect `A`, `Bx`, constant-table list elements, stack size, and duplicate-name diagnostics.

- [x] **Step 4: Bind keywords and pack kwargs**

Complete `msFunctionBindArgs`: linearly search `paramNames` for each keyword, reject an already filled slot, lazily allocate a dict for unmatched names when `hasKwArgs`, and always install an empty dict when declared. Store the kwargs dict in scratch before calling `msDictSet` so it remains reachable. Use the exact duplicate/unexpected TypeError messages.

- [x] **Step 5: Dispatch CALL_KW for MS and C functions**

Validate that `Bx` names a list whose elements are strings and whose length matches available keyword values. Build `MsCallArgs` over the caller stack and use the same frame helper as `CALL`.

For every C call, allocate a per-call stable `argv` array and copy the positionals; with keywords, allocate `n + 2k` entries and append each name/value pair. Do not borrow `co->stack` or scratch, so same-coroutine reentry and relocation cannot invalidate the callback's arguments. Save `oldKeywordCount`, set `L->cKeywordCount = k`, invoke with `argc = n + 2k`, restore the old count immediately after callback on both success and failure, and free the array. Replace callable and arguments with the returned object as in `CALL`.

- [x] **Step 6: Verify keyword paths and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'functions/keyword_args.ms'
python run_tests.py --filter 'functions/kwargs.ms'
python run_tests.py --filter 'functions/err_*kwarg.ms'
python run_tests.py --filter 'functions/err_kw_dup_literal.ms'
python run_tests.py --filter 'builtin/print.ms'
ctest --test-dir build --output-on-failure
```

Expected: output matches exactly, all negative companions pass, existing print behavior remains green, and CTests pass.

```bash
git add src/compiler/ms_compiler.c src/vm tests/c/test_compiler.c tests/c/test_vm.c tests/ms/functions
git commit -m '✨ feat(functions): support keyword arguments'
```

### Task 5: Implement multiple returns and tail-call frame reuse

**Files:**
- Create: `tests/ms/functions/multi_return.ms`
- Create: `tests/ms/functions/tail_call.ms`
- Modify: `src/compiler/ms_compiler.c`
- Modify: `src/vm/ms_vm.c`
- Test: `tests/c/test_compiler.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write return and tail-call fixtures**

Create `multi_return.ms`:

```ms
func none() {
    return
}

func one() {
    return 7
}

func pair() {
    return 3, 4
}

func conditional(value) {
    if value {
        return value, value + 1
    }
    return 0
}

assert(none() is nil)
assert(one() == 7)
first, second := pair()
assert(first == 3)
assert(second == 4)
third, fourth := conditional(10)
assert(third == 10)
assert(fourth == 11)
assert(conditional(false) == 0)
print("multi return ok")
```

Create `tail_call.ms`:

```ms
func isEven(value) {
    if value == 0 {
        return true
    }
    return isOdd(value - 1)
}

func isOdd(value) {
    if value == 0 {
        return false
    }
    return isEven(value - 1)
}

assert(isEven(100000))
assert(isOdd(99999))
assert(isEven(0))
assert(isOdd(0) == false)
print("tail call ok")
```

- [x] **Step 2: Verify the new behavior is red**

Run:

```bash
python run_tests.py --filter 'functions/multi_return.ms'
python run_tests.py --filter 'functions/tail_call.ms'
```

Expected: multiple return is E307 and deep mutual recursion hits RecursionError.

- [x] **Step 3: Emit return forms and TAIL_CALL**

Replace `msCompilerCompileReturn` with zero-value nil loading, single-expression compilation, and `BUILD_LIST count` for two or more values. Add a call helper accepting the desired final opcode, or rewrite only the just-emitted `CALL`/`CALL_KW` opcode to `TAIL_CALL` when `returnStmt.values.count == 1` and the value node is `MS_AST_CALL`. Do not tail-optimize calls nested inside any other expression. Preserve line metadata and exact stack deltas.

Add C shape tests for zero/single/multiple returns, direct positional and keyword tail calls, and a non-tail binary expression that must remain `CALL`.

- [x] **Step 4: Reuse frames for MS tail calls**

Factor call preparation so `CALL` and `TAIL_CALL` share argument decoding and binding. For an MS tail call, bind into scratch before changing the current frame, validate the target window against the existing stack capacity, move bound values to `frame->baseIndex`, nil-fill remaining locals, set `stackTop = base + localCount`, replace frame Proto/upvalues, and set `pc = 0`. Do not increment `frameCount`. Task 14 will insert upvalue closing before this reuse.

For a C-function tail call, use the ordinary C invocation path, then place its result in the current frame return slot and execute the same teardown as `RETURN`. Restore `cKeywordCount` before teardown on both success and error.

- [x] **Step 5: Verify tail calls and commit**

Run:

```bash
cmake --build build
python run_tests.py --filter 'functions/multi_return.ms'
python run_tests.py --filter 'functions/tail_call.ms'
python run_tests.py --filter 'functions/err_recursion.ms'
python run_tests.py --filter 'functions/*.ms'
ctest --test-dir build --output-on-failure
```

Expected: 100000-level mutual recursion succeeds, the non-tail recursion negative still fails at the limit, and all tests pass.

```bash
git add src/compiler/ms_compiler.c src/vm/ms_vm.c tests/c/test_compiler.c tests/c/test_vm.c tests/ms/functions
git commit -m '✨ feat(functions): add multiple returns and tail calls'
```

### Task 6: Harden metadata, malformed calls, and OOM cleanup

**Files:**
- Modify: `tests/c/test_proto.c`
- Modify: `tests/c/test_compiler.c`
- Modify: `tests/c/test_vm.c`
- Modify: production files only for failures exposed by this task

- [x] **Step 1: Add focused metadata and compiler failure coverage**

Extend existing fixtures rather than creating a second harness. Cover:

```c
MS_ASSERT_EQ(2, child->paramCount);
MS_ASSERT_EQ(1, child->defaultCount);
MS_ASSERT_TRUE(child->hasVarArgs);
MS_ASSERT_TRUE(child->hasKwArgs);
MS_ASSERT_TRUE(child->paramNames != NULL);
MS_ASSERT_EQ(0, strcmp(msStringData(child->paramNames[0]), "first"));
MS_ASSERT_EQ(0, strcmp(msStringData(child->paramNames[1]), "second"));
```

Compile a full `func combined(first, second = 2, *rest, **options)` and assert local slots 0/1/2/3. Drive existing iterate-until-success compiler OOM fixtures through parameter-name arrays, default expressions, keyword-name lists, nested functions, and tail calls; every failed compile must destroy its Proto tree and finish with zero live blocks after fixture teardown.

- [x] **Step 2: Add direct VM binding and malformed-instruction coverage**

Add C cases for positional/default/keyword mixtures, duplicate binding, unknown keywords, empty and nonempty varargs/kwargs, defaults sharing identity, invalid name-table constants, non-string table entries, keyword stack underflow, excessive frames, MAKE defaults ownership, C keyword-count restoration after success and NULL return, and tail-call window reuse. Use existing `MsVmFixture` and C callback helpers; do not add a new test executable.

- [x] **Step 3: Run fail-after injection and fix only exposed ownership bugs**

Run:

```bash
cmake --build build
ctest --test-dir build -R 'test_(proto|compiler|vm)' --output-on-failure
```

Expected: all three test executables pass under `/WX`, every iterate-until-success case eventually succeeds, and allocation stats return to the fixture baseline. If a failure exposes an ownership bug, make the smallest production fix and rerun all three executables.

- [x] **Step 4: Commit hardening coverage and fixes**

```bash
git add src tests/c
git commit -m '✅ test(functions): cover call binding and cleanup'
```

If no production change was needed, stage only `tests/c`.

### Task 7: Update task status and verify the deliverable

**Files:**
- Modify: `docs/tasks/13-functions-calls.md`
- Modify: `docs/tasks/README.md`
- Modify: `docs/superpowers/specs/2026-11-10-task-13-functions-calls-design.md`
- Modify: `docs/superpowers/plans/2026-11-10-task-13-functions-calls.md`

- [x] **Step 1: Record actual behavior and verified limits**

Change task 13 status to `✅` in both task files. Check only acceptance items verified in this worktree. Preserve these boundaries: closures are task 14, methods are task 15, container mutation/membership semantics are task 16, exception objects are task 23, tuples replace temporary list packing in task 32, and async execution is task 43. Mark executed plan checkboxes `[x]` and record code-level deviations beside affected steps.

- [x] **Step 2: Check formatting, artifact placement, and change scope**

Run:

```bash
git diff --check
python tools/check_build_artifacts.py .
git status --short
```

Expected: no whitespace errors, no artifacts outside `build/`, and only planned source/test/documentation changes.

- [x] **Step 3: Verify Debug and Release end to end**

Run:

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
```

Expected: both configurations build without warnings, all 14 CTests pass in each configuration, and every script passes through both direct drivers. Do not claim ASAN verification on this MSVC toolchain.

- [x] **Step 4: Inspect the final diff and repository state**

Run:

```bash
git diff --stat main...HEAD
git status --short
```

Expected: only planned source, tests, and documentation are in the change set; build output is ignored; no unexpected files are untracked.

- [x] **Step 5: Commit completion documentation**

```bash
git add docs/tasks/13-functions-calls.md docs/tasks/README.md docs/superpowers
git commit -m '📝 docs(tasks): complete functions and calls'
```

## Execution notes

- Task 1 uses `choose` rather than `select` for the conditional lambda variable because `select` is a reserved keyword. The function-object destruction path in `src/object/ms_object.c` also releases the defaults array.
- Task 2 leaves the keyword-form default assertion for Task 4. `src/parser/ms_parser.c` supplements compiler validation by diagnosing a required parameter after a default with E313; dedicated parser and compiler tests pin the diagnostic.
- Tasks 3 and 4 assert script-visible list/dict contents through `str(...)` and inspect individual elements/entries in direct C tests. Index expressions remain task 16; no index production semantics were added.
- Task 4 gives every C callback a per-call stable `argv` copy for both positional and keyword calls, so same-coroutine reentry and stack/scratch relocation cannot invalidate the callback's arguments. The compiler enforces n≤255 and k≤65535 independently. OOM tests cover sticky compile errors, C `argv` allocation, and the second dict insertion as well as earlier allocation points.
- Task 5 encodes positional `TAIL_CALL` with `Bx=0` and keyword `TAIL_CALL` with `Bx=namesIndex+1`; the VM reads `Bx-1`. A keyword name table at index 65535 reports E309, with no nil constant-pool reservation.
- Task 6 includes `nodeDepth`, real stack relocation, same-coroutine C reentry, and precise fail-after OOM coverage through successful retry and clean teardown.
- Final verification on Windows with MSVC/Ninja passed Debug and Release builds, 14/14 CTests per configuration, and 84/84 scripts per configuration. ASAN, Linux, and macOS were not verified.
