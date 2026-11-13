# Task 15 Class Basics Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver classes without inheritance, including dynamic instance attributes, instance/static/bound methods, construction, related builtins, and deterministic value semantics.

**Architecture:** Add a private string-keyed name table and three heap object layouts in `ms_class`. Compile class bodies to method function objects assembled by `MAKE_CLASS`; use stack-only receiver binding for positional method calls and generic bound methods elsewhere. Reuse the existing `MsCallArgs`, function binding, frame, closure, and error-unwinding machinery.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3 script driver, mslang script tests.

**Design:** `docs/superpowers/specs/2026-11-14-task-15-class-basics-design.md`

**Worktree:** `.worktrees/task-15-class-basics`; branch `task-15-class-basics`.

---

## File map

- Create `src/object/ms_class.h` and `src/object/ms_class.c`: name tables, class/instance/bound-method objects, attribute lookup, and public attribute wrappers.
- Modify `src/object/ms_object.c`: release table storage and add identity hashing.
- Modify `src/parser/ms_parser.c`: accept `pass` in class bodies while retaining contextual `static` parsing.
- Modify `src/compiler/ms_compiler.c`: compile classes, attributes, method calls, and attribute assignment operators.
- Modify `src/vm/ms_vm.h` and `src/vm/ms_vm.c`: execute the six class/attribute opcodes, method calls, bound calls, and instantiation.
- Modify `src/vm/ms_state_internal.h` and `src/vm/ms_state.c`: cache the `__init__` name.
- Modify `src/vm/ms_builtin.c`: class representations and `type`/`isinstance`/attribute builtins.
- Modify `include/mslang/object.h`: expose the existing C API attribute shapes.
- Modify `CMakeLists.txt`: compile `ms_class.c`.
- Modify `tests/c/test_parser.c` and `tests/c/test_compiler.c`: cover class-body `pass` and emitted instruction shapes.
- Create `tests/ms/class/`: every positive and negative fixture listed in `docs/tasks/15-class-basics.md`.
- Modify `docs/tasks/05-bytecode-proto.md`, `docs/language/08-vm-internals.md`, `docs/tasks/15-class-basics.md`, and `docs/tasks/README.md`: align bytecode and record verified completion.

Run commands from the Worktree root. Keep Debug output in `build/` and Release output in `build/release/`. Do not claim ASAN, Linux, or macOS verification on this host.

### Task 1: Compile and instantiate basic classes

**Files:**
- Create: `src/object/ms_class.h`, `src/object/ms_class.c`, `tests/ms/class/class_basic.ms`, `class_basic.out`, `err_missing_self.ms`, `.exit`, `err_class_body_stmt.ms`, `.exit`, `err_inheritance.ms`, `.exit`
- Modify: `CMakeLists.txt`, `src/parser/ms_parser.c`, `src/compiler/ms_compiler.c`, `src/object/ms_object.c`, `src/vm/ms_vm.c`, `src/vm/ms_builtin.c`
- Test: `tests/c/test_parser.c`, `tests/c/test_compiler.c`

- [x] **Step 1: Write the basic class fixtures and instruction-shape test**

Create `class_basic.ms` with an empty class, a class with two methods, a class alias, and a function that returns its class argument. Assert identity, construct the empty class, check its deterministic representation, and print `<class 'A'>` followed by `class basic ok`; put exactly those two lines in `class_basic.out`. Add the three compile-error fixtures and set each `.exit` to `2`.

Extend `parser.classDecl` with `pass`, and add a compiler test compiling `class A { pass }` that expects `LOAD_CONST <static-count 0>`, `MAKE_CLASS A=0`, `STORE_GLOBAL`, then the ordinary nil return.

- [x] **Step 2: Verify the new tests are red**

Run:

```bash
python run_tests.py --filter 'class/*.ms'
./build/test_parser.exe
./build/test_compiler.exe
```

Expected: class scripts fail with E202/E307 or assertion exit 3; the parser/compiler tests fail before implementation.

- [x] **Step 3: Add name tables and object storage**

Declare the exact structures from the design, with `MsClass` beginning with the same `header` and `name` fields as `MsType`. Provide:

```c
void msNameTableInit(struct MsNameTable* table);
void msNameTableDestroy(MsState* L, struct MsNameTable* table);
struct MsObject* msNameTableGet(const struct MsNameTable* table, const struct MsString* key);
MsResult msNameTableSet(MsState* L, struct MsNameTable* table, struct MsString* key, struct MsObject* value);
bool msNameTableDelete(struct MsNameTable* table, const struct MsString* key);
struct MsObject* msNewClass(MsState* L, struct MsString* name);
MsResult msClassAddMethod(MsState* L, struct MsClass* klass, struct MsString* name, struct MsObject* fn);
MsResult msClassAddStatic(MsState* L, struct MsClass* klass, struct MsString* name, struct MsObject* fn);
struct MsObject* msClassFindMethod(struct MsClass* klass, const struct MsString* name);
struct MsObject* msClassFindStatic(struct MsClass* klass, const struct MsString* name);
struct MsObject* msNewInstance(MsState* L, struct MsClass* klass);
struct MsObject* msNewBoundMethod(MsState* L, struct MsObject* receiver, struct MsObject* callable);
void msClassReleaseStorage(struct MsClass* klass);
void msInstanceReleaseStorage(struct MsInstance* instance);
```

Use `(struct MsString*)-1` as the tombstone, 8 initial slots, linear probing, cached hashes, and rehash at `fill * 3 >= capacity * 2`. `msNameTableSet` updates an existing key before growing. Constructors use `msObjectAlloc` and set OOM on failure; release helpers free only table buffers.

Add `src/object/ms_class.c` to the `mslang` target and dispatch class/instance release from `msObjectReleaseStorage`.

- [x] **Step 4: Compile class declarations**

In `parseClassDecl`, accept `MS_TOKEN_KW_PASS` by appending `parsePass(p)` to the class body. Remove the compiler's blanket static-method rejection. Add `msCompilerCompileClass` that:

```c
if (node->as.classDecl.superclass != NULL) {
  msCompilerReport(c, node, 307, "inheritance is not supported yet (task 25)");
  return;
}
```

For each instance method require a first ordinary parameter whose bytes equal `self`. Emit each method name with `msCompilerEmitConstObject`, emit its function through the same helper used by ordinary functions without binding its name, then emit static methods, an integer static count, and:

```c
msCompilerEmitABC(c, MS_OP_MAKE_CLASS, (uint8_t)methodCount, (uint16_t)classNameIndex,
    -2 * (methodCount + staticCount));
msCompilerBindName(c, node->as.classDecl.name, node->as.classDecl.nameLen, node);
```

Reject more than 255 instance methods. Register `MS_AST_CLASS_DECL` in statement compilation.

- [x] **Step 5: Execute MAKE_CLASS and basic construction**

Validate `A`, the static-count integer, constant name, and the complete stack shape before mutation. Allocate the class and keep it in a temporary stack slot above all method pairs while table insertions allocate. Fill statics from the top and methods below them, restore `stackTop` to the pair base, and replace the temporary root with the class result.

Add an internal call helper with this contract:

```c
MsResult msVmCallValue(MsState* L, struct MsCoroutine* co, struct MsObject* callable,
    const struct MsCallArgs* args, struct MsObject** out);
```

It invokes C functions through `msVmInvokeCFunction`, or pushes an MS function at `co->stackTop + 1` and runs to the old frame depth. `msClassInstantiate` allocates and roots the instance in the caller's callable slot, prepends it to positional arguments, calls `__init__` through the helper, discards the initializer result, and returns the instance. With no initializer, reject nonzero positional or keyword counts.

Extend `CALL`, `CALL_KW`, and `TAIL_CALL` with class and bound-method branches. Bound calls prepend `receiver` while preserving keyword names/values. Cache `__init__` in `MsState` during state initialization.

Add class/instance formatting in `msBuiltinWriteValue`; retain `<type 'int'>` for embedded builtin types and use `<class 'A'>` for allocated classes. Make `type(instance)` return `instance->klass`.

- [x] **Step 6: Verify and commit basic classes**

Run:

```bash
cmake --build build
python run_tests.py --filter 'class/class_basic.ms'
python run_tests.py --filter 'class/err_*.ms'
ctest --test-dir build --output-on-failure
```

Verified: the basic class script and all three compile negatives pass; all 14 CTests pass. The full `__init__` and bound-call paths are implemented by their later failing fixtures rather than ahead of tests.

### Task 2: Implement dynamic attributes and attribute builtins

**Files:**
- Create: `tests/ms/class/instantiate.ms`, `instantiate.out`, `attributes.ms`, `attributes.out`, `err_no_such_attr.ms`, `.exit`, `err_set_class_attr.ms`, `.exit`, `err_del_missing_attr.ms`, `.exit`
- Modify: `src/object/ms_class.h`, `src/object/ms_class.c`, `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`, `src/vm/ms_builtin.c`, `include/mslang/object.h`

- [x] **Step 1: Write attribute fixtures and verify red**

Create `instantiate.ms` with `Point.__init__(self, x, y)`, two independently initialized instances, an empty class, and `str(point) == "<Point instance>"`; print `instantiate ok`. Cover top-level writes, overwrite, method shadowing, delete, `hasattr`, two/three-argument `getattr`, `setattr`, and `delattr`; use several attributes to exercise table growth and deletion. Add independent missing-read, class-write/delete, and missing-delete negatives with exit 1. Run `python run_tests.py --filter 'class/attributes.ms'` and expect an opcode assertion or compile error.

- [x] **Step 2: Add the shared attribute protocol**

Implement:

```c
struct MsObject* msObjGetAttr(MsState* L, struct MsObject* obj, struct MsString* name);
MsResult msObjSetAttr(MsState* L, struct MsObject* obj, struct MsString* name, struct MsObject* value);
MsResult msObjDelAttr(MsState* L, struct MsObject* obj, struct MsString* name);
bool msObjHasAttr(MsState* L, struct MsObject* obj, struct MsString* name);
struct MsObject* msObjLoadMethod(MsState* L, struct MsObject* obj, struct MsString* name,
    struct MsObject** receiver);
```

Instance lookup order is attrs, methods, statics; class lookup order is statics, methods. `msObjGetAttr` allocates a bound method only for an instance method. `msObjLoadMethod` returns `nil` as receiver for fields, statics, and class method access, and the object itself only for an instance method. Builtin `MsType` objects are not cast to `MsClass`; they report no attributes.

Add `msGetAttr`, `msSetAttr`, `msHasAttr`, and `msDelAttr` wrappers that intern the C name and forward to the shared protocol. Register the five attribute builtins; `hasattr` uses nonallocating lookup and `getattr` uses it only for the default-value form.

- [x] **Step 3: Compile and execute attribute operations**

Emit `GET_ATTR Bx` after an attribute target. For a single attribute assignment, emit target then value then `SET_ATTR Bx` with stack delta -2. Emit `DEL_ATTR Bx` after the target with delta -1. For augmented attribute assignment, save the target and resulting value in hidden locals so the target is evaluated once and `SET_ATTR` receives object then value. Attribute inc/dec is outside the task 15 acceptance list and retains an explicit not-implemented diagnostic.

VM handlers validate the name constant and stack shape. `GET_ATTR` replaces the object with the result, `SET_ATTR` pops value and object, and `DEL_ATTR` pops the object. Errors propagate through `msVmPropagatedErrorAt`.

- [x] **Step 4: Verify and commit attributes**

Verified: attribute, initialization, and all negative class fixtures pass; the full suite passes 106/106 scripts and all 14 CTests. The obsolete attribute-augmentation compile-error fixture was removed after its positive replacement passed.

### Task 3: Bind instance, static, and first-class methods

**Files:**
- Create: `tests/ms/class/methods.ms`, `methods.out`, `static_methods.ms`, `static_methods.out`, `err_call_noncallable_attr.ms`, `.exit`
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`

- [x] **Step 1: Write method fixtures and verify red**

Cover direct calls, explicit `self` reads/writes, locals versus attributes, bound-method extraction, passing bound methods to functions, binding before later attribute shadowing, static calls through class and instance, and same-named static/instance methods. Include a keyword call through an attribute to exercise the generic fallback. Run both positive filters and expect missing `LOAD_METHOD` support.

- [x] **Step 2: Emit fast positional and generic keyword method calls**

When `CALL` has an `MS_AST_ATTR` callee, no keywords, and `tail == false`, compile only the target, emit `LOAD_METHOD` with delta +1, compile arguments, then emit:

```c
msCompilerEmitABC(c, MS_OP_CALL_METHOD, (uint8_t)positionalCount, 0, -(int)positionalCount - 1);
```

For keyword or tail calls, compile the attribute with `GET_ATTR` and retain `CALL_KW`/`TAIL_CALL`, preserving existing calling conventions.

- [x] **Step 3: Execute stack-only method binding**

`LOAD_METHOD` replaces `[obj]` with `[recvSlot, callable]` without allocating. `CALL_METHOD` normalizes both bound and unbound shapes to a callable immediately before contiguous arguments:

```c
struct MsObject* receiver = co->stack[base - 2];
struct MsObject* callable = co->stack[base - 1];
co->stack[base - 2] = callable;
if (msObjectTag(receiver) == MS_TYPE_NIL) {
  memmove(co->stack + base - 1, co->stack + base, (size_t)argc * sizeof(*co->stack));
  --base;
} else {
  co->stack[base - 1] = receiver;
  ++args.posLen;
  --base;
}
args.pos = co->stack + base;
```

Then share the ordinary function/C-function dispatch. A field containing nil or a noncallable value reaches the normal not-callable error.

- [x] **Step 4: Verify and commit methods**

Verified: direct, bound, static, keyword, tail, closure-capturing, and noncallable method cases pass. The full suite passes 109/109 scripts and all 14 CTests. Static methods with an ordinary first parameter named `self` required a narrow parser context adjustment.

### Task 4: Complete initialization, identity, and hashing semantics

**Files:**
- Create: `tests/ms/class/init_protocol.ms`, `init_protocol.out`, `type_and_identity.ms`, `type_and_identity.out`, `err_init_args.ms`, `.exit`
- Modify: `src/object/ms_object.c`, `src/vm/ms_builtin.c`, `src/vm/ms_vm.c`

- [x] **Step 1: Write constructor and identity fixtures and verify red**

Cover ignored `__init__` return values, calls to another method during initialization, nested construction, initializer arity errors, no-initializer argument errors, `type`, `isinstance`, `is`, `==`, `!=`, and truthiness. Run both positive filters and the no-initializer negative before changing code.

- [x] **Step 2: Finish value dispatch**

Add identity hash cases:

```c
case MS_TYPE_CLASS:
case MS_TYPE_INSTANCE:
  return msHashMix64((uint64_t)(uintptr_t)obj);
```

Implement `isinstance` by accepting only a class second argument, comparing `instance->klass` for instances and `obj->header.type` for other values. Keep class, instance, and bound-method equality on the existing identity fallback and truthiness on the existing default-true branch. Fix constructor edge cases exposed by the fixtures without changing the specified return-discard behavior.

- [x] **Step 3: Verify and commit semantics**

Verified: all 19 class scripts and the full 114/114 script suite pass, along with all 14 CTests. `type` and `isinstance` are complete; identity hash coverage is deliberately driven by the following C hardening task.

### Task 5: Exercise error cleanup and allocation failures

**Files:**
- Modify: `tests/c/test_vm.c`, `tests/c/test_object.c`, `src/object/ms_class.c`, `src/vm/ms_vm.c`

- [x] **Step 1: Add focused C regression cases to existing test files**

Add table growth/tombstone/replacement and close-state allocation-balance checks to `test_object.c`. Add malformed `MAKE_CLASS`, method-stack underflow, and constructor OOM cases to the existing VM allocation-failure tests. Each check must call the public/internal operation directly and assert `L->errorResult` plus balanced allocations after fixture teardown.

- [x] **Step 2: Verify the new failure cases and fix only demonstrated defects**

Run `./build/test_object.exe` and `./build/test_vm.exe`. If a case fails, trace the owning stack slot or table buffer and make the smallest cleanup correction. Do not alter the unrelated `PushFrameGrowsScratchWithAliasedArguments` address-change assertion.

- [x] **Step 3: Verify and commit hardening**

Verified: 28/28 object tests, 68/68 VM tests, all 14 CTests, and 114/114 scripts pass. Identity hashing was implemented after its new assertion failed; malformed stack and OOM cases found no additional cleanup defect.

### Task 6: Align documentation and run final verification

**Files:**
- Modify: `docs/tasks/05-bytecode-proto.md`, `docs/language/08-vm-internals.md`, `docs/tasks/15-class-basics.md`, `docs/tasks/README.md`, this plan

- [x] **Step 1: Align bytecode and task documentation**

Document `MAKE_CLASS A=m Bx=name`, the method-pair/static-count stack layout, the exact `LOAD_METHOD`/`CALL_METHOD` shapes, and attribute operand behavior. Do not mark completion until the following checks pass. Afterward check only demonstrated acceptance items, note Windows MSVC Debug/Release coverage without ASAN/Linux/macOS claims, and set task 15 plus the index to ✅.

- [x] **Step 2: Run complete Debug verification**

```bash
cmake --build build
python run_tests.py
ctest --test-dir build --output-on-failure
python tools/check_build_artifacts.py .
git diff --check
```

Verified after review fixes: 115/115 MS scripts and all 14 CTests pass in Debug; artifact and whitespace checks produce no failures. Deep bound-method tail recursion, C initializer errors, extreme class metadata, temporary roots, and table-key/child visitation have explicit regressions.

- [x] **Step 3: Run complete Release verification**

```bash
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
python run_tests.py --mslang build/release/mslang.exe
ctest --test-dir build/release --output-on-failure
python tools/check_build_artifacts.py .
```

Verified after review fixes: the same 115/115 MS scripts and all 14 CTests pass in Release; all outputs remain under `build/`.

- [x] **Step 4: Review and commit the verified change set**

Inspect `git status --short --branch`, `git diff --stat main...HEAD`, `git diff --check main...HEAD`, and the full diff. Confirm no direct `malloc`, no `MsDict` dependency in `ms_class`, no inheritance/magic-method expansion, no list/dict usage in new class fixtures, and balanced storage cleanup. Record actual test counts and implementation deviations in this plan. Commit documentation with `📝 docs(class): complete task 15`.

- [ ] **Step 5: Merge only after a clean verified Worktree**

From the primary checkout run:

```bash
git merge --no-ff task-15-class-basics -m '🔧 chore(class): merge task 15'
```

Run the full Debug MS/CTest/artifact checks on `main`. When green, remove the Worktree and delete `task-15-class-basics`; confirm the final branch list and clean status.
