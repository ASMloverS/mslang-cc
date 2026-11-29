# Task 25 Class Inheritance and Magic Methods Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver single inheritance, explicit `super`, static-method inheritance, the complete task-25 magic-method protocol, script exception subclasses, subclass-aware C APIs, and method-version propagation without regressing tasks 15, 23, or 24.

**Architecture:** Extend the existing `MsClass`/`MsException` representation and route all lookup through the single base chain. Reuse `msVmCallObject` and the existing call stack for script protocols; centralize implicit magic lookup in `ms_class.c`, then connect operators, builtins, containers, and VM opcodes to those protocol entries.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-30-task-25-class-inheritance-design.md` and the canonical contract in `docs/tasks/25-class-inheritance.md`.

**Worktree:** `.worktrees/task-25-class-inheritance`; branch `task-25-class-inheritance`.

**Starting point:** `1c6e834`; Task 1 records a fresh baseline rather than assuming earlier verification remains valid.

**Execution record:** Implemented through commits `af69eeb` (acceptance fixtures), `f5b2238` (object model), `da1c6de` (inheritance and super), `c62465d` (core protocols), `ba7bcf4` (comparison/hash), `c730d32` (operator protocols), `ed30acd` (exception subclasses), `0c6e72e` (review invariants), `82e0c84` (edge cases), and `6756159` (shared instance checks).

**Review:** Independent review plus parallel reuse, quality, and efficiency reviews found protocol-lifetime and edge-case issues. Regression fixtures now cover GC pressure, nested frame growth, dict/list mutation, CType misuse, numeric `pow()`, per-level class MRO, rebasing rejection, and bounded dict retries; all confirmed findings were fixed and retested.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 20/20 CTests and 319/319 scripts. Changed headers pass standalone `/W4 /WX` probes; artifact, whitespace, line-width, and `git diff --check` checks pass. Linux, macOS, and ASAN remain unverified.

---

## File map

- Modify `src/object/ms_object.{c,h}`: `MsType.base/flags`, built-in initialization, function `homeClass` marking, subclass storage lifetime.
- Modify `src/object/ms_class.{c,h}`: embedded type, MRO, subclass registration/versioning, magic names and stateful object protocols, subclass tests and instance checks.
- Modify `src/object/ms_exception.c`: exception flags/base migration and custom subclass construction.
- Modify `src/object/ms_operator.c`: instance arithmetic, unary, comparison, equality, and truth dispatch.
- Modify `src/object/ms_dict.c`: stateful equality/hash for script-instance keys.
- Modify `src/vm/ms_function.{c,h}`: `homeClass` initialization and ownership.
- Modify `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`: rooted magic-name cache initialization/teardown.
- Modify `src/vm/ms_opcode.{c,h}`, `src/compiler/ms_compiler.c`, `src/vm/ms_vm.c`: base clause stack layout, `MS_OP_LOAD_SUPER`, protocol-aware instructions and calls.
- Modify `src/vm/ms_builtin.{c,h}`: str/repr/bool/len/int/float/hash/callable/isinstance/issubclass wiring.
- Modify `include/mslang/object.h`, `src/api/ms_object.c`: public subclass-aware `msIsInstance` API.
- Modify `tests/c/test_object.c`, `test_vm.c`, `test_compiler.c`, `test_gc.c`, `test_c_api.c`: focused low-level invariants.
- Create `tests/ms/inheritance/` and `tests/ms/magic/`: all acceptance scripts and `.exit` companions from the task contract.
- Remove `tests/ms/class/err_inheritance.ms` and its `.exit`: inheritance is no longer a compile error.
- Modify `docs/tasks/25-class-inheritance.md`, `docs/tasks/README.md`, this plan: final status and evidence.

Run every command from the Worktree root. Generated files stay below `build/`; use `build/release/` and `build/shared/` for additional configurations.

### Task 1: Establish the baseline and add inheritance acceptance fixtures

**Files:**
- Create: `tests/ms/inheritance/basic.ms`, `static_inherit.ms`, `type_and_isinstance.ms`
- Create: `tests/ms/inheritance/err_base_not_class.ms`, `err_base_builtin.ms` and `.exit` files
- Remove: `tests/ms/class/err_inheritance.ms`, `tests/ms/class/err_inheritance.exit`

- [x] **Step 1: Configure and test the untouched baseline**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: build and all existing tests pass. Record exact CTest and script totals in this plan.

Baseline result at `0897664`: Windows MSVC Debug passed 20/20 CTests and 278/278 scripts.

- [x] **Step 2: Write failing inheritance and type tests**

Include a three-level chain, override, inherited constructor, dynamic base expression, static inheritance, and subtype checks. Representative assertions:

```ms
class Animal {
  func __init__(self, name) { self.name = name }
  func speak(self) { return "animal:" + self.name }
  static func kingdom() { return "Animalia" }
}
class Dog < Animal {
  func speak(self) { return "dog:" + self.name }
}
class Puppy < Dog { pass }
func base() { return Animal }
class Adopted < base() { pass }
p := Puppy("P")
assert(p.speak() == "dog:P")
assert(Puppy.kingdom() == "Animalia")
assert(isinstance(p, Animal))
assert(isinstance(p, Puppy))
assert(!isinstance(Animal("A"), Puppy))
assert(issubclass(Puppy, Animal))
assert(issubclass(Puppy, Puppy))
assert(!issubclass(Animal, Puppy))
assert(type(p) == Puppy)
print("inheritance basic ok")
```

Give both invalid-base scripts `.exit` containing `1`; use `class A < 1 { pass }` and `class A < int { pass }` respectively.

- [x] **Step 3: Run the new fixtures and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "inheritance/*.ms"
```

Expected: inheritance definitions fail at compile time with the task-15 unsupported-inheritance diagnostic. Do not skip or weaken any fixture.

- [x] **Step 4: Commit acceptance fixtures and this plan**

```bash
git add docs/superpowers/plans/2026-11-30-task-25-class-inheritance.md tests/ms/inheritance tests/ms/class/err_inheritance.ms tests/ms/class/err_inheritance.exit
git commit -m "✅ test(class): add task 25 inheritance fixtures"
```

### Task 2: Add the inheritance object model and MRO with C tests

**Files:**
- Modify: `src/object/ms_object.{c,h}`, `src/object/ms_class.{c,h}`, `src/object/ms_exception.c`
- Modify: `src/vm/ms_function.{c,h}`, `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`
- Test: `tests/c/test_object.c`, `tests/c/test_gc.c`

- [x] **Step 1: Write failing MRO, version, and GC tests**

Construct `A`, `B`, and `C`, attach different functions to each, set `B.type.base = A` and `C.type.base = B`, then assert nearest-method wins, static lookup walks the chain, adding to `A` increments every descendant version, and `homeClass` is the class passed to `msClassAddMethod`. Add a GC pressure case with only the root class reachable and verify base, subclasses, methods, and `homeClass` survive.

Use the new public-internal surface exactly:

```c
#define MS_TYPE_FLAG_SCRIPT_CLASS 0x1u
#define MS_TYPE_FLAG_EXCEPTION 0x2u
void msClassNoteMethodChanged(struct MsClass* klass);
bool msClassIsSubclass(const struct MsObject* derived, const struct MsObject* base);
```

- [x] **Step 2: Run focused tests and confirm compilation failure**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc)" --output-on-failure
```

Expected: compilation fails on the new fields/API before implementation.

- [x] **Step 3: Implement type embedding, MRO, and version propagation**

Embed `struct MsType type` as the first `MsClass` member, migrate `klass->name` and `klass->base` consumers to `klass->type.name` and `klass->type.base`, and initialize built-in `MsType` entries with NULL base and zero flags. Add `methodVersion`, `subclasses`, `subclassCount`, and `subclassCap`; register direct subclasses through `msRealloc`. Set `homeClass` only for script function objects in `msClassAddMethod`.

Implement linear lookup:

```c
struct MsObject* msClassFindMethod(struct MsClass* klass, const struct MsString* name) {
  for (struct MsType* current = &klass->type; current != NULL; current = current->base) {
    if ((current->flags & MS_TYPE_FLAG_SCRIPT_CLASS) == 0) {
      continue;
    }
    struct MsClass* currentClass = (struct MsClass*)current;
    struct MsObject* method = msNameTableGet(&currentClass->methods, name);
    if (method != NULL) {
      return method;
    }
  }
  return NULL;
}
```

Mirror that loop for statics. Increment a class and recurse over direct subclasses for every method/static insertion or overwrite. Mark `type.base`, all subclasses, and `MsFunction.homeClass`; free only the subclass array buffer during class storage release.

- [x] **Step 4: Preserve built-in exception behavior during migration**

Set `MS_TYPE_FLAG_SCRIPT_CLASS | MS_TYPE_FLAG_EXCEPTION` on built-in exception classes and assign their parent through `type.base`. Make `msExceptionClassIsA` and `msExceptionFromObject` consume the unified chain. Keep `MsException.instance.klass` and the existing allocation size unchanged.

- [x] **Step 5: Run object, exception, GC, and full C regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|gc|vm|c_api)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "class/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "exceptions/*.ms"
```

Expected: all pre-existing tests pass; new inheritance scripts remain red until compiler wiring.

- [x] **Step 6: Commit the object model**

```bash
git add src/object/ms_object.c src/object/ms_object.h src/object/ms_class.c src/object/ms_class.h src/object/ms_exception.c src/vm/ms_function.c src/vm/ms_function.h src/vm/ms_state_internal.h src/vm/ms_state.c tests/c/test_object.c tests/c/test_gc.c
git commit -m "✨ feat(class): add inheritance object model"
```

### Task 3: Compile class bases and implement explicit super

**Files:**
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_opcode.{c,h}`, `src/vm/ms_vm.c`, `src/object/ms_class.{c,h}`
- Create: `tests/ms/inheritance/super_calls.ms`, `err_super_*.ms` and `.exit` files
- Test: `tests/c/test_compiler.c`, `tests/c/test_vm.c`

- [x] **Step 1: Add failing bytecode and super acceptance tests**

Assert a base class emits before `MAKE_CLASS` and `super.m(x)` emits `LOAD_LOCAL 0`, `MS_OP_LOAD_SUPER`, then `CALL_METHOD`. The script must cover constructor chaining, override dispatch, three-level lookup, and a method inherited by a subclass whose `super` starts at its defining class:

```ms
class A {
  func __init__(self, x) { self.x = x }
  func value(self) { return self.x }
}
class B < A {
  func __init__(self, x) { super.__init__(x + 1) }
  func value(self) { return super.value() * 2 }
}
class C < B { pass }
assert(C(4).value() == 10)
print("super_calls ok")
```

Add the contract's top-level, nested-function/lambda, static-method, value-use, and attribute-without-call negatives with exit `2`; add no-base and missing-method negatives with exit `1`.

- [x] **Step 2: Run focused tests and verify red behavior**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "inheritance/*.ms"
```

Expected: `MS_OP_LOAD_SUPER` and the new compiler paths are missing; base tests still fail.

- [x] **Step 3: Implement base stack layout and runtime validation**

Remove the inheritance rejection, compile `node->as.classDecl.superclass` before method pairs, or emit `MS_OP_LOAD_NIL` when absent. Adjust `MAKE_CLASS` stack delta and base index by one slot. Validate the slot before class allocation, reject non-classes and built-in non-exception classes with `TypeError`, set flags/base, register subclasses, and preserve the class object as a rooted stack value throughout method insertion. Emit the `__eq__` without `__hash__` warning only after the class is fully assembled.

- [x] **Step 4: Implement LOAD_SUPER and compiler context checks**

Add the opcode metadata and dispatch. Resolve the current frame's `function->homeClass`, start at `homeClass->type.base`, find only an instance method, and replace stack top with `[self, callable]`. Raise `AttributeError` on no base or missing method. Track method context and function nesting in the compiler so every forbidden `super` shape is diagnosed with exit `2` rather than compiled as a global name.

- [x] **Step 5: Run all inheritance and focused C tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm|object|gc)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "inheritance/*.ms"
```

Expected: all inheritance fixtures pass with their declared exit codes; C tests pass.

- [x] **Step 6: Commit inheritance execution**

```bash
git add src/compiler/ms_compiler.c src/vm/ms_opcode.c src/vm/ms_opcode.h src/vm/ms_vm.c src/object/ms_class.c src/object/ms_class.h tests/c/test_compiler.c tests/c/test_vm.c tests/ms/inheritance
git commit -m "✨ feat(class): compile inheritance and super calls"
```

### Task 4: Add rooted magic names and representation, truth, and conversion protocols

**Files:**
- Modify: `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`, `src/gc/ms_gc.c`, `src/object/ms_class.{c,h}`
- Modify: `src/vm/ms_builtin.{c,h}`, `src/vm/ms_vm.c`, `src/object/ms_operator.c`
- Create: `tests/ms/magic/str_repr.ms`, `bool_len.ms`, `convert.ms` and return-type negative fixtures

- [x] **Step 1: Write failing representation, truth, and conversion scripts**

Cover inherited `__str__`, `__repr__` fallback, explicit-instance-attribute non-shadowing, `__bool__` precedence over `__len__`, zero-length fallback, all conditional/logical entries, `__int__`, and `__float__`. Representative checks:

```ms
class Empty {
  func __len__(self) { return 0 }
  func __str__(self) { return "empty" }
  func __repr__(self) { return "Empty()" }
  func __int__(self) { return 7 }
  func __float__(self) { return 2.5 }
}
e := Empty()
assert(str(e) == "empty")
assert(repr(e) == "Empty()")
assert(!e)
assert(!bool(e))
assert(int(e) == 7)
assert(float(e) == 2.5)
print("magic core ok")
```

Add separate exit-1 scripts for non-str representation, non-bool truth, negative/non-int length, and wrong conversion result types.

- [x] **Step 2: Verify the new magic tests fail**

```bash
python run_tests.py --mslang build/mslang.exe --filter "magic/*.ms"
```

Expected: default representation/truth and numeric conversion errors produce assertion failures or exit 1 where success is required.

- [x] **Step 3: Implement magic lookup and checked call helpers**

Define `MsMagicId` through `MS_MAGIC_COUNT`, initialize every name once in `MsState`, and mark the cache as GC roots. Implement `msMagicFind` over instance method MRO only. Add an internal call helper that prepends self, forwards positional arguments, and returns `MsResult` plus an output slot through `msVmCallObject`.

Implement `msObjectStr`/`msObjectRepr` fallback, `MsResult msObjectTruthy(..., bool* out)`, and conversion branches with exact return-type checks. Preserve non-instance fast paths and never clear a script exception to continue a fallback.

- [x] **Step 4: Wire every truth and display consumer**

Route VM conditional jumps, `not`, boolean builtins, print/format, `str`, and `repr` through the stateful entries. Keep the existing default `<Class instance>` and exception default strings when no magic method exists. Ensure explicit `obj.__str__()` still uses normal attribute lookup while implicit `str(obj)` ignores instance attributes and statics.

- [x] **Step 5: Run core magic and regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(vm|object|gc)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "magic/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "class/*.ms"
```

Expected: core magic fixtures and all regressions pass.

- [x] **Step 6: Commit core protocols**

```bash
git add src/vm/ms_state_internal.h src/vm/ms_state.c src/gc/ms_gc.c src/object/ms_class.c src/object/ms_class.h src/vm/ms_builtin.c src/vm/ms_builtin.h src/vm/ms_vm.c src/object/ms_operator.c tests/ms/magic
git commit -m "✨ feat(object): add core magic protocols"
```

### Task 5: Implement equality, ordering, and hashing end to end

**Files:**
- Modify: `src/object/ms_class.{c,h}`, `src/object/ms_operator.c`, `src/object/ms_dict.c`, `src/vm/ms_builtin.c`, `src/vm/ms_vm.c`
- Create: `tests/ms/magic/compare.ms` and comparison/hash negative fixtures
- Test: `tests/c/test_object.c`, `tests/c/test_vm.c`

- [x] **Step 1: Write failing comparison and dict-key tests**

Cover left/right `__eq__` fallback, default `__ne__` negation, identity shortcut, all four ordering operators and chained comparison, matching `__eq__`/`__hash__` dict keys, and identity hash fallback. Include a class whose key equality and hash are value-based:

```ms
class Key {
  func __init__(self, value) { self.value = value }
  func __eq__(self, other) { return self.value == other.value }
  func __ne__(self, other) { return self.value != other.value }
  func __hash__(self) { return self.value }
  func __lt__(self, other) { return self.value < other.value }
}
d := {Key(3): "three"}
assert(d[Key(3)] == "three")
assert(Key(1) < Key(2))
assert(Key(1) != Key(2))
print("magic compare ok")
```

Add exit-1 cases for non-bool comparison results, non-int hash, and missing ordering methods.

- [x] **Step 2: Run comparison tests and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "magic/compare*.ms"
```

Expected: value equality and user hash are not observed.

- [x] **Step 3: Implement stateful equality and hash entries**

Add `MsResult msObjectEq(MsState*, MsObject*, MsObject*, bool*)` and `MsResult msObjectHashValue(..., uint32_t*)`. Use pointer identity first; for equality try left then right `__eq__`, require bool, and implement `__ne__` fallback without double invocation. Mix `__hash__` int results with the existing integer finalizer and preserve identity fallback.

- [x] **Step 4: Connect VM, builtins, and dict internals**

Route EQ/NE, ordered comparison and compare-chain helpers, `hash()`, and dict key lookup/insertion through the stateful functions. Propagate errors without converting them into a false comparison or a missing key. Keep primitive/container behavior unchanged where no script instance is involved.

- [x] **Step 5: Run comparison, container, and C regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(object|vm|gc)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "magic/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "containers/*.ms"
```

Expected: all magic and `tests/ms/containers/` fixtures pass, together with the focused C regressions.

- [x] **Step 6: Commit comparison protocols**

```bash
git add src/object/ms_class.c src/object/ms_class.h src/object/ms_operator.c src/object/ms_dict.c src/vm/ms_builtin.c src/vm/ms_vm.c tests/c/test_object.c tests/c/test_vm.c tests/ms/magic
git commit -m "✨ feat(object): add magic comparison and hashing"
```

### Task 6: Implement arithmetic, container, and callable protocols

**Files:**
- Modify: `src/object/ms_operator.c`, `src/object/ms_class.{c,h}`, `src/vm/ms_vm.c`, `src/vm/ms_builtin.c`
- Create: `tests/ms/magic/arith.ms`, `container.ms`, `call.ms` and protocol negative fixtures

- [x] **Step 1: Write failing arithmetic, container, and call tests**

Cover every operator named by the task contract, compound assignment, inherited methods, no reflected `1 + obj`, get/set/delete index, `in`/`not in`, `len`, explicit `__iter__`/`__enter__`, `__call__` argument forwarding, inherited call, and `callable()`:

```ms
class Box {
  func __init__(self, value) { self.value = value }
  func __add__(self, other) { return Box(self.value + other.value) }
  func __neg__(self) { return Box(-self.value) }
  func __len__(self) { return 1 }
  func __getitem__(self, key) { return self.value }
  func __contains__(self, item) { return item == self.value }
  func __call__(self, delta) { return self.value + delta }
}
b := Box(4)
assert((b + Box(3)).value == 7)
assert((-b).value == -4)
assert(b["anything"] == 4)
assert(4 in b)
assert(len(b) == 1)
assert(b(5) == 9)
assert(callable(b))
print("magic operators ok")
```

Add exit-1 scripts for missing subscript/call, non-bool contains, and no-right-add behavior. Test all remaining arithmetic and bitwise methods in `arith.ms`, not only the representative methods above.

- [x] **Step 2: Run the operator fixtures and verify red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "magic/*.ms"
```

Expected: arithmetic/container/call cases fail because instance dispatch is absent.

- [x] **Step 3: Implement operator dispatch without reflection**

Map each opcode to its `MsMagicId`, call only the left operand's method for binary arithmetic/bit operations, and call the sole operand for neg/pos/invert. Return arithmetic results without extra type checks. Missing methods take the existing `TypeError` path; `pow()` and `MS_OP_POW` share the same implementation.

- [x] **Step 4: Implement container and call dispatch**

Connect INDEX/SET_INDEX/DEL_INDEX/IN, `len`, and instance CALL to `__getitem__`, `__setitem__`, `__delitem__`, `__contains__`, `__len__`, and `__call__`. `__contains__` and `__len__` use checked results; item assignment/deletion propagate script results and errors. `callable()` returns true exactly for existing callables or instances with `__call__` in MRO.

- [x] **Step 5: Run all magic and VM regressions**

```bash
cmake --build build
ctest --test-dir build -R "test_(vm|object|gc)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "magic/*.ms"
```

Expected: every magic fixture and focused regression passes.

- [x] **Step 6: Commit operator protocols**

```bash
git add src/object/ms_operator.c src/object/ms_class.c src/object/ms_class.h src/vm/ms_vm.c src/vm/ms_builtin.c tests/ms/magic
git commit -m "✨ feat(vm): dispatch magic operator protocols"
```

### Task 7: Finish exception subclasses and public type APIs

**Files:**
- Modify: `src/object/ms_exception.c`, `src/object/ms_class.{c,h}`, `src/vm/ms_vm.c`, `src/vm/ms_builtin.c`
- Modify: `include/mslang/object.h`, `src/api/ms_object.c`
- Create: `tests/ms/inheritance/exception_subclass.ms` and invalid isinstance/issubclass fixtures
- Test: `tests/c/test_c_api.c`, `tests/c/test_gc.c`

- [x] **Step 1: Write failing exception-subclass and C API tests**

Cover zero/one-argument default message, custom `__init__` dynamic attrs, custom `__str__`, multi-level matching, catching as both subclass and `Exception`, and non-matching `ValueError`. Add C assertions for `msIsInstance` across parent/child, identity, invalid class argument, and non-instance built-in values. Use the required signature:

```c
bool msIsInstance(MsState* L, MsObject* obj, MsObject* classObj);
```

- [x] **Step 2: Run exception and C API tests to verify red behavior**

```bash
cmake --build build
ctest --test-dir build -R "test_(c_api|gc)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "inheritance/exception_subclass.ms"
```

Expected: script exception classes currently take the default exception-only constructor and ignore custom script initialization; the public API is absent or identity-only.

- [x] **Step 3: Implement unified subclass-aware construction and checks**

Route all script classes through one instantiation path. For exception classes allocate with `msExceptionNew`; when MRO supplies `__init__`, prepend the new exception instance and invoke it, otherwise apply the existing 0/1 positional message validation. Ordinary classes retain existing no-init argument errors. Implement `msClassIsSubclass`/`msIsInstance` and connect both builtins with argument validation.

- [x] **Step 4: Verify exception attributes, GC, and raise/match behavior**

Keep fixed attrs ahead of dynamic attrs and methods, mark all added references, and confirm `msExceptionIsA` handles arbitrary script depth. Do not special-case individual exception names in the compiler or VM.

- [x] **Step 5: Run inheritance, exceptions, C API, and GC tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(c_api|gc|vm|object)" --output-on-failure
python run_tests.py --mslang build/mslang.exe --filter "inheritance/*.ms"
python run_tests.py --mslang build/mslang.exe --filter "exceptions/*.ms"
```

Expected: all pass with no leak or invalid `MsException` layout detection.

- [x] **Step 6: Commit exception and API completion**

```bash
git add include/mslang src/api src/object/ms_exception.c src/object/ms_class.c src/object/ms_class.h src/vm/ms_vm.c src/vm/ms_builtin.c tests/c/test_c_api.c tests/c/test_gc.c tests/ms/inheritance
git commit -m "✨ feat(exception): support script exception subclasses"
```

### Task 8: Review, simplify, verify, and merge

**Files:**
- Review: every changed source/header/test file
- Modify: `docs/tasks/25-class-inheritance.md`, `docs/tasks/README.md`, this plan

- [x] **Step 1: Audit specification coverage and resource safety**

Map every task-25 acceptance bullet to code and at least one test. Review GC root balance around class assembly and nested magic calls, coroutine stack restoration, dict error propagation, `homeClass` definition-class semantics, exception allocation size, subclass array ownership, no-reflection behavior, and compiler rejection of every invalid `super` form. Run the required code-review/simplification skills and fix only confirmed task-related findings.

- [x] **Step 2: Run the complete static Debug suite**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: full CTest and script suites pass. Record exact totals.

- [x] **Step 3: Run static Release and shared Debug suites**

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

Expected: all three configurations build and pass complete suites.

- [x] **Step 4: Run formatting, header, artifact, and whitespace checks**

Compile each changed self-contained header in a tiny translation unit from `build/` with MSVC `/W4 /WX`, placing `/Fo` and `/Fd` under `build/`. Check changed files for tabs, trailing whitespace, CRLF, and lines over 120 columns. Run:

```bash
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: no violations and no task-unrelated generated files.

- [x] **Step 5: Update task status and verification record**

Mark task 25 and only verified acceptance items complete. Record exact test totals, configurations, review outcomes, and unverified Linux/macOS/sanitizer coverage in the task and this plan; update the task index.

- [x] **Step 6: Commit final fixes and documentation**

```bash
git add src include tests docs/tasks/25-class-inheritance.md docs/tasks/README.md docs/superpowers/plans/2026-11-30-task-25-class-inheritance.md
git commit -m "📝 docs(class): complete task 25"
```

- [x] **Step 7: Merge and clean up after final green verification**

From the main Worktree, confirm it is clean, merge `task-25-class-inheritance` with a concise conforming merge commit if needed, delete the development branch, and remove only this task Worktree. Verify `main` contains the task commits and `git worktree list` no longer contains `.worktrees/task-25-class-inheritance`.
