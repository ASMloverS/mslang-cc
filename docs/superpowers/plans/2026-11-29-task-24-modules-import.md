# Task 24 Modules and Import Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver mslang's complete module system with static imports, unified native/script registration, path resolution, cached execution, circular imports, module namespaces, and entry-module metadata.

**Architecture:** Reuse the existing `MsModule` object and native method initialization. Add a focused import/registry layer and platform path shim, associate each VM frame with its module, and compile import AST into the existing import opcodes.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-29-task-24-modules-import-design.md` and the canonical contract in `docs/tasks/24-modules-import.md`.

**Worktree:** `.worktrees/task-24-modules-import`; branch `task-24-modules-import`.

**Baseline:** `129d336`; Windows MSVC Debug passes 18/18 CTests and 268/268 scripts.

**Execution record:** Implemented through commits `c4f3561` (acceptance fixtures), `33358f5` (path layer), `7c53fbd` (registry), `ad3a9a3` (script imports), `88cbc9b` (explicit stdlib imports), `e79659e` (review fixes), `07ac030` (syntax retry coverage), and `40b7927` (portable fixture paths).

**Review:** Self-review covered GC roots, nested VM unwinding, function definition modules, registry rollback under active exceptions, literal decoding, stack restoration, native priority, and C API compatibility. Confirmed issues were fixed before final verification.

**Final verification:** Windows MSVC static Debug, static Release, and shared Debug each pass 20/20 CTests and 278/278 scripts. New headers pass an MSVC `/W4 /WX` standalone include probe; an isolated executable-home layout verifies `lib/` imports. Linux, macOS, and ASAN remain unverified.

---

## File map

- Create `src/platform/ms_path.{c,h}`: six narrow path primitives with Windows/POSIX implementations.
- Create `src/module/ms_module.{c,h}`: registry primitives, script module construction, import resolution, execution, cache rollback, and main-module creation.
- Modify `src/object/ms_module.{c,h}`, `src/api/ms_module.c`: native metadata and registration through the unified registry.
- Modify `src/vm/ms_state_internal.h`, `src/vm/ms_state.c`, `src/api/ms_state.c`, `src/gc/ms_gc.c`: registry and main-module ownership, GC roots, evaluation lifetime.
- Modify `src/vm/ms_eval.{c,h}`: compile-and-execute helpers shared by public evaluation and import.
- Modify `src/vm/ms_vm.{c,h}`: frame module inheritance, module globals, import opcode execution and errors.
- Modify `src/compiler/ms_compiler.c`: three import forms, constants, scope-aware stores, and stack accounting.
- Modify `src/cli/main.c`: direct script execution through the main-module path.
- Modify `stdlib/fmt/ms_mod_fmt.c`, `stdlib/strings/ms_mod_strings.c`, `stdlib/ms_std_math.c`: remove global module aliases.
- Modify `CMakeLists.txt`: compile new source files and add focused C coverage where required.
- Create `tests/ms/modules/` and `tests/fixtures/modules/`: acceptance scripts, module trees, and companion files.
- Modify affected `tests/ms/stdlib/` fixtures and `docs/tasks/README.md`, `docs/tasks/24-modules-import.md`: explicit imports and final status.

Run all commands from the Worktree root. All generated files stay below `build/`; use `build/release/` and `build/shared/` for additional configurations.

### Task 1: Establish the baseline and add failing acceptance fixtures

**Files:**
- Create: `tests/ms/modules/*.ms` and companion `.env`/`.cliargs`/`.exit`/`.err` files
- Create: `tests/fixtures/modules/**`

- [x] **Step 1: Configure and test the untouched baseline**

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: the build and all existing tests pass; record both CTest and script totals in this plan.

- [x] **Step 2: Add import-form, cache, and path fixtures**

Create `import_forms.ms` with these representative assertions, plus parenthesized `from` imports and a function-local import:

```ms
import "strings"
import "strings" as text
from "strings" import split, toUpper

assert(strings.toUpper("a") == "A")
assert(text.toLower("B") == "b")
assert(toUpper("c") == "C")
assert(split("a,b", ",") == ["a", "b"])
print("import_forms ok")
```

Create the module trees listed in the task contract: `basic/`, `cycle/`, `cycle_hard/`, `shadow/`, `namecheck/`, `guarded/`, and `bad/`. Use `shared_log.entries` to observe execution counts and relative imports in package fixtures.

- [x] **Step 3: Add failure, circular, metadata, and process fixtures**

Create cache identity, native priority, hard-cycle `AttributeError`, missing-name, syntax-error retry, uncaught missing import, and `-e` relative-import cases. Each successful script ends with its specified `print`; each uncaught failure declares exit `1`. Every `MS_PATH` companion uses an absolute fixture path within the Worktree, represented with the driver's supported path text and verified on Windows.

- [x] **Step 4: Run the new suite and verify expected red behavior**

```bash
python run_tests.py --mslang build/mslang.exe --filter "modules/*.ms"
```

Expected: import fixtures fail at compile time because import AST is not compiled; no test is removed, skipped, or weakened.

- [x] **Step 5: Commit design, plan, and acceptance fixtures**

```bash
git add docs/superpowers/specs/2026-11-29-task-24-modules-import-design.md docs/superpowers/plans/2026-11-29-task-24-modules-import.md tests/ms/modules tests/fixtures/modules
git commit -m "✅ test(module): add task 24 acceptance fixtures"
```

### Task 2: Implement platform path primitives with focused tests

**Files:**
- Create: `src/platform/ms_path.h`, `src/platform/ms_path.c`
- Create: `tests/c/test_path.c`
- Modify: `CMakeLists.txt`

- [x] **Step 1: Write failing normalization and file tests**

Cover `a/./b/../c`, mixed separators, absolute paths, joining, dirname, regular-file detection, and executable-directory success. On Windows also cover drive-letter normalization and case-folded registry keys. Use this exact public surface:

```c
bool msPathIsAbsolute(const char* path);
bool msPathIsFile(const char* path);
char* msPathJoin(const char* dir, const char* name);
char* msPathDirName(const char* path);
char* msPathNormalize(const char* path);
char* msPathExeDir(void);
```

- [x] **Step 2: Build and confirm the test fails to link or compile**

```bash
cmake --build build --target test_path
```

Expected: failure because the path header and implementations do not yet exist.

- [x] **Step 3: Implement the six primitives**

Use Win32 `GetFullPathNameW`, `GetModuleFileNameW`, and file attributes on Windows; use `realpath`-free lexical normalization with `getcwd`, `stat`, and `/proc/self/exe` where available on POSIX. Do not resolve symlinks for normalized import identity. Allocate returned buffers with `msAlloc`, return NULL on invalid input/OOM/system failure, and free only with `msFree`.

- [x] **Step 4: Run focused and existing C tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(path|common|memory)" --output-on-failure
```

Expected: PASS with strict warnings enabled and no leaked path allocations.

- [x] **Step 5: Commit the path layer**

```bash
git add CMakeLists.txt src/platform/ms_path.c src/platform/ms_path.h tests/c/test_path.c
git commit -m "✨ feat(platform): add module path primitives"
```

### Task 3: Unify module objects and the registry

**Files:**
- Create: `src/module/ms_module.h`, initial `src/module/ms_module.c`
- Modify: `src/object/ms_module.{c,h}`, `src/api/ms_module.c`, `src/vm/ms_state_internal.h`, `src/api/ms_state.c`, `src/gc/ms_gc.c`
- Test: `tests/c/test_c_api.c`, `tests/c/test_gc.c`

- [x] **Step 1: Add failing registry and native metadata tests**

Assert native modules expose `__file__ is nil`, registry add/find/remove round-trips, adding the same module under another key succeeds, and a different object under the same key raises a runtime error. Add a GC pressure case proving registered modules and their attrs survive.

- [x] **Step 2: Run focused tests and verify red behavior**

```bash
cmake --build build
ctest --test-dir build -R "test_(c_api|gc)" --output-on-failure
```

Expected: compile failure for the new registry API and assertion failure for native `__file__`.

- [x] **Step 3: Implement registry ownership and native integration**

Rename `builtinModules` to `modules`, create it as a dict root, and implement:

```c
struct MsObject* msModuleRegistryFind(MsState* L, const char* key);
MsResult msModuleRegistryAdd(MsState* L, const char* key, struct MsObject* module);
void msModuleRegistryRemove(MsState* L, const char* key);
struct MsObject* msModulesLookupByName(MsState* L, const char* name);
```

Validate arguments, module tags, allocation failures, and conflicting identities. Route `msRegisterModule` through `msModuleRegistryAdd`; preserve `msModuleFind` as a wrapper and initialize native `__file__` to nil.

- [x] **Step 4: Run registry, object, and GC tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(c_api|gc|object)" --output-on-failure
```

Expected: PASS, including allocation-failure and root-count checks.

- [x] **Step 5: Commit the registry**

```bash
git add src/module src/object/ms_module.c src/object/ms_module.h src/api/ms_module.c src/vm/ms_state_internal.h src/api/ms_state.c src/gc/ms_gc.c tests/c/test_c_api.c tests/c/test_gc.c CMakeLists.txt
git commit -m "✨ feat(module): unify native module registry"
```

### Task 4: Implement script import resolution and execution

**Files:**
- Modify: `src/module/ms_module.{c,h}`, `src/vm/ms_eval.{c,h}`, `src/vm/ms_state_internal.h`, `src/api/ms_state.c`
- Test: `tests/ms/modules/import_paths.ms`, `import_cache.ms`, `import_errors.ms`, `import_circular.ms`

- [x] **Step 1: Keep the focused script tests red**

```bash
python run_tests.py --mslang build/mslang.exe --filter "modules/import_*.ms"
```

Expected: import AST compilation still fails; this records the next implementation boundary.

- [x] **Step 2: Add compile-file and module execution primitives**

Refactor `ms_eval.c` so source reading, parsing, Proto construction, and module execution can be called without recursively using public global evaluation. Expose only the narrow internal helpers needed by `ms_module.c`. Implement `msModulesExecFile`, preserving existing module attrs and propagating syntax/runtime failures.

- [x] **Step 3: Implement resolution and first-import lifetime**

Implement empty-path rejection, registry-first lookup, relative base checks, dynamic `MS_PATH` parsing, install `lib/`, `.ms` before `__init__.ms`, canonical path caching, dual registration, pre-execution registration, and rollback. Add:

```c
MsResult msModulesImportPathFrom(MsState* L, const char* path, const char* importerDir,
    struct MsObject** outModule);
MsResult msModulesImportPath(MsState* L, const char* path, struct MsObject** outModule);
struct MsObject* msModulesNewMain(MsState* L, const char* scriptPath);
```

Root new modules across every allocation and execution. Delete only keys added by the failed import and leave pre-existing cache entries untouched. Add the dynamic-library hook as an empty static function at the documented point.

- [x] **Step 4: Build the import layer and run low-level regression tests**

```bash
cmake --build build
ctest --test-dir build -R "test_(c_api|gc|object|vm)" --output-on-failure
```

Expected: C build and tests PASS; script imports remain red until the next task wires opcodes.

- [x] **Step 5: Commit the import engine**

```bash
git add src/module src/vm/ms_eval.c src/vm/ms_eval.h src/vm/ms_state_internal.h src/api/ms_state.c
git commit -m "✨ feat(module): resolve and execute script imports"
```

### Task 5: Wire compiler and VM import semantics

**Files:**
- Modify: `src/compiler/ms_compiler.c`, `src/vm/ms_vm.{c,h}`, `src/vm/ms_eval.c`, `src/object/ms_class.c`, `src/vm/ms_builtin.c`
- Test: `tests/ms/modules/*.ms`, `tests/c/test_compiler.c`, `tests/c/test_vm.c`

- [x] **Step 1: Add focused failing bytecode and module-global tests**

Assert simple import emits `MS_OP_IMPORT`, alias/default stores use the correct name, from import emits `MS_OP_IMPORT_FROM` with ordered names, and local import uses local storage. Add VM tests for isolated module globals and missing attributes.

- [x] **Step 2: Run compiler and VM tests to verify red**

```bash
cmake --build build
ctest --test-dir build -R "test_(compiler|vm)" --output-on-failure
```

Expected: failures on unimplemented import AST and module frame behavior.

- [x] **Step 3: Compile all three import forms**

Extract the default binding after the final slash or backslash, reject an empty binding as a syntax diagnostic, add path/name constants, emit the import instructions with correct stack deltas, and reuse `msCompilerEmitStoreName`. Mark module-level import bindings with the same global-scope bookkeeping as declarations.

- [x] **Step 4: Execute imports in module-aware frames**

Add `struct MsModule* module` to `MsCallFrame`, propagate it into function calls, and make top-level execution select the target module. Load globals from module attrs with builtin/C API fallback and store globals into module attrs. Implement both import opcodes, importer dirname derivation, ordered from-attribute pushes, `ImportError`, and `AttributeError` propagation. Ensure `dir(module)` enumerates attrs.

- [x] **Step 5: Run module scripts and C regression tests**

```bash
cmake --build build
python run_tests.py --mslang build/mslang.exe --filter "modules/*.ms"
ctest --test-dir build -R "test_(compiler|vm|object|gc)" --output-on-failure
```

Expected: all module acceptance fixtures and focused C tests PASS.

- [x] **Step 6: Commit compiler and VM wiring**

```bash
git add src/compiler/ms_compiler.c src/vm/ms_vm.c src/vm/ms_vm.h src/vm/ms_eval.c src/object/ms_class.c src/vm/ms_builtin.c tests/c/test_compiler.c tests/c/test_vm.c
git commit -m "✨ feat(vm): execute module import opcodes"
```

### Task 6: Migrate entry points and standard-library tests

**Files:**
- Modify: `src/cli/main.c`, `src/vm/ms_eval.c`, `stdlib/fmt/ms_mod_fmt.c`, `stdlib/strings/ms_mod_strings.c`, `stdlib/ms_std_math.c`
- Modify: existing fmt/strings/math script tests

- [x] **Step 1: Run all scripts to expose global-alias dependencies**

```bash
python run_tests.py --mslang build/mslang.exe
```

Expected: existing scripts still pass before alias removal; identify every fmt/strings/math global use before editing.

- [x] **Step 2: Add explicit imports and main-module assertions**

Add the narrow required import to each affected existing test. Verify direct scripts see `__name__ == "__main__"`, imported modules see their path name, REPL evaluations retain variables, and `msEvalString` embedding behavior remains compatible.

- [x] **Step 3: Remove native global aliases and route script entry through main modules**

Keep `msRegisterModule` registration, remove only `msSetGlobal` calls that expose module objects as globals, and execute direct files with `msModulesNewMain`. Preserve the CLI's temporary `os` args dict and exit-code behavior.

- [x] **Step 4: Run the complete Debug suite**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py --mslang build/mslang.exe
```

Expected: every CTest and script passes, including embedding and all pre-task-24 fixtures.

- [x] **Step 5: Commit entry and stdlib migration**

```bash
git add src/cli/main.c src/vm/ms_eval.c stdlib tests/ms
git commit -m "♻️ refactor(stdlib): require explicit module imports"
```

### Task 7: Review, simplify, and verify deliverables

**Files:**
- Modify: `docs/tasks/24-modules-import.md`, `docs/tasks/README.md`, this plan
- Verify: all changed source and test files

- [x] **Step 1: Review specification coverage and resource safety**

Check every acceptance bullet against code and a test. Review GC root balance, nested import unwinding, registry rollback ownership, Windows path casing, allocation failure, frame module inheritance, REPL state, and public C API compatibility. Run the required review skills and address confirmed findings without broad refactors.

- [x] **Step 2: Run static and shared configurations**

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

Expected: all three configurations build and pass their complete test suites.

- [x] **Step 3: Run formatting, header, and artifact checks**

Compile each new public-internal header in a tiny translation unit from `build/` with MSVC `/W4 /WX`, `/Fo` and `/Fd` under `build/`. Check changed files for tabs, trailing whitespace, CRLF, and lines over 120 columns. Run:

```bash
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: no violations and no untracked build output outside ignored `build/`.

- [x] **Step 4: Update task status and verification record**

Mark task 24 and its acceptance criteria complete only for verified items. Record exact test totals, configurations, commits, review outcomes, and unverified non-Windows platforms in this plan and the task index.

- [x] **Step 5: Commit documentation and final fixes**

```bash
git add docs/tasks/24-modules-import.md docs/tasks/README.md docs/superpowers/plans/2026-11-29-task-24-modules-import.md
git commit -m "📝 docs(module): complete task 24"
```

- [x] **Step 6: Merge and clean up after final green verification**

From the main Worktree, confirm it is clean, merge `task-24-modules-import` with a concise conforming commit if a merge commit is needed, delete the development branch, and remove only the completed task Worktree. Verify `main` contains the task commit and `git worktree list` no longer contains the task path.
