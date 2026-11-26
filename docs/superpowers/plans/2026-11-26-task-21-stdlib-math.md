# Task 21 Standard Library math Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Deliver the C-backed `math` module with four constants, all 23 specified functions, strict numeric types, categorized errors, and int64-safe integer operations.

**Architecture:** Add one self-contained stdlib module with thin C11 wrappers and shared argument/integer helpers. Register it through the existing builtin registry and temporarily bind it to global `math`, matching fmt/strings until task 24 implements import.

**Tech Stack:** C11, MSVC/CMake/Ninja on Windows, CTest, Python 3, mslang script fixtures.

**Design:** `docs/superpowers/specs/2026-11-26-task-21-stdlib-math-design.md`

**Worktree:** `.worktrees/task-21-stdlib-math`; branch `task-21-stdlib-math`.

**Baseline:** Windows MSVC Debug: 18/18 CTests and 199/199 scripts pass at `931978d`.

---

## File map

- Create `stdlib/ms_std_math.{c,h}`: argument checks, math wrappers, integer algorithms, constants, module definition, and registration.
- Modify `stdlib/ms_stdlib.c`: append math to the startup registration chain.
- Modify `CMakeLists.txt`: add `stdlib/ms_std_math.c` to `MSLANG_SOURCES`.
- Create `tests/ms/stdlib/math/`: positive, error-category, and GC script fixtures with `.exit`/`.err` companions.
- Modify `docs/tasks/21-stdlib-math.md`, `docs/tasks/README.md`, and this plan: transition wording, completion status, and actual verification records.

Run all commands from the Worktree root. Configure static Debug in `build/`, static Release in `build/release/`, and shared Debug in `build/shared/`; every compiler output must remain below `build/`.

### Task 1: Write the complete failing script acceptance suite

**Files:**
- Create: `tests/ms/stdlib/math/{module,constants,round_abs,pow_log,trig,predicates,int_funcs,gc_pressure}.ms`
- Create: `tests/ms/stdlib/math/errors_*.ms` with `.exit` and `.err` companions

- [x] **Step 1: Add module, constants, rounding, and absolute-value fixtures**

Use the existing global-module convention. Verify every exported name and use `type(value) == type(0)` or `type(value) == type(0.0)` for type preservation.

```ms
// module.ms
assert(math.__name__ == "math")
assert(math.__doc__ == "mathematical functions and constants")
names := [
    "floor", "ceil", "trunc", "abs", "sqrt", "pow", "exp", "log", "log2", "log10",
    "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "isNaN", "isInf", "isFinite",
    "gcd", "lcm", "factorial",
]
for i := 0; i < len(names); i++ {
    assert(hasattr(math, names[i]))
}
print("module ok")
```

```ms
// constants.ms
assert(math.pi > 3.14159265 and math.pi < 3.14159266)
assert(math.e > 2.71828182 and math.e < 2.71828183)
assert(math.isInf(math.inf) and math.inf > 1e308)
assert(math.inf == math.inf)
assert(math.nan != math.nan and math.isNaN(math.nan))
print("constants ok")
```

```ms
// round_abs.ms
assert(math.floor(7) == 7 and type(math.floor(7)) == type(0))
assert(math.ceil(-7) == -7 and type(math.ceil(-7)) == type(0))
assert(math.trunc(0) == 0 and type(math.trunc(0)) == type(0))
assert(math.floor(-2.5) == -3.0 and type(math.floor(-2.5)) == type(0.0))
assert(math.floor(3.7) == 3.0)
assert(math.ceil(-2.5) == -2.0 and math.ceil(2.1) == 3.0)
assert(math.trunc(-2.9) == -2.0 and math.trunc(2.9) == 2.0)
assert(math.abs(-3) == 3 and type(math.abs(-3)) == type(0))
assert(math.abs(3) == 3 and math.abs(0) == 0)
assert(math.abs(-2.5) == 2.5 and type(math.abs(-2.5)) == type(0.0))
assert(math.abs(0.0) == 0.0)
print("round abs ok")
```

- [x] **Step 2: Add pow/log, trig, predicates, integer, and GC fixtures**

Define this helper in each floating-point fixture that needs it:

```ms
func isClose(actual, expected) {
    return math.abs(actual - expected) < 1e-12
}
```

Cover these exact successful assertions, adding the helper and a final `print("<group> ok")` to each file:

```ms
// pow_log.ms
assert(isClose(math.sqrt(2), 1.4142135623730951))
assert(math.pow(2, 10) == 1024.0 and type(math.pow(2, 10)) == type(0.0))
assert(isClose(math.pow(2.0, 0.5), math.sqrt(2)))
assert(math.pow(-8, 2) == 64.0 and math.pow(0, 0) == 1.0)
assert(math.exp(0) == 1.0 and math.isInf(math.exp(1000.0)))
assert(isClose(math.log(math.e), 1.0))
assert(isClose(math.log(8, 2), 3.0))
assert(isClose(math.log2(1024), 10.0))
assert(isClose(math.log10(1000), 3.0))

// trig.ms
assert(math.sin(0) == 0.0 and math.cos(0) == 1.0)
assert(isClose(math.sin(math.pi / 2), 1.0))
assert(isClose(math.tan(math.pi / 4), 1.0))
assert(isClose(math.asin(1), math.pi / 2))
assert(isClose(math.acos(-1), math.pi))
assert(isClose(math.atan(1), math.pi / 4))
assert(isClose(math.atan2(1, 1), math.pi / 4))
assert(math.atan2(0, 0) == 0.0)

// predicates.ms
assert(not math.isNaN(1) and not math.isInf(1) and math.isFinite(1))
assert(not math.isNaN(1.5) and not math.isInf(1.5) and math.isFinite(1.5))
assert(not math.isNaN(math.inf) and math.isInf(math.inf) and not math.isFinite(math.inf))
assert(math.isInf(-math.inf) and not math.isFinite(-math.inf))
assert(math.isNaN(math.nan) and not math.isInf(math.nan) and not math.isFinite(math.nan))

// int_funcs.ms
assert(math.gcd(12, 18) == 6 and math.gcd(-12, 18) == 6)
assert(math.gcd(0, 5) == 5 and math.gcd(0, 0) == 0)
assert(math.gcd(-9223372036854775808, 2) == 2)
assert(math.lcm(4, 6) == 12 and math.lcm(-4, 6) == 12)
assert(math.lcm(0, 7) == 0 and math.lcm(-9223372036854775808, 0) == 0)
assert(math.factorial(0) == 1 and math.factorial(1) == 1)
assert(math.factorial(20) == 2432902008176640000)
assert(type(math.gcd(2, 4)) == type(0) and type(math.lcm(2, 4)) == type(0))
```

In `gc_pressure.ms`, run 2000 iterations that allocate results from `sqrt`, `pow`, `sin`, `gcd`, and `factorial`, then recheck constants and representative results. Do not assert timing.

- [x] **Step 3: Add one negative fixture per first failing call**

Each script contains exactly the named call, its `.exit` contains `1`, and its `.err` contains the listed category:

```text
TypeError: errors_type_sqrt_string=math.sqrt("x")
TypeError: errors_type_floor_bool=math.floor(true)
TypeError: errors_type_gcd_float=math.gcd(1.5, 2)
TypeError: errors_type_lcm_bool=math.lcm(true, 2)
TypeError: errors_type_factorial_float=math.factorial(3.0)
TypeError: errors_type_is_nan_string=math.isNaN("x")
TypeError: errors_type_pow_arity=math.pow(2)
TypeError: errors_type_log_arity=math.log(8, 2, 3)
ValueError: errors_value_sqrt=math.sqrt(-1)
ValueError: errors_value_log_zero=math.log(0)
ValueError: errors_value_log_base_zero=math.log(8, 0)
ValueError: errors_value_log_base_one=math.log(8, 1)
ValueError: errors_value_log2_negative=math.log2(-3)
ValueError: errors_value_log10_zero=math.log10(0)
ValueError: errors_value_asin=math.asin(2)
ValueError: errors_value_acos=math.acos(-2)
ValueError: errors_value_pow_negative_fraction=math.pow(-2, 0.5)
ValueError: errors_value_pow_zero_negative=math.pow(0, -1)
ValueError: errors_value_factorial_negative=math.factorial(-1)
ValueError: errors_overflow_abs_min=math.abs(-9223372036854775808)
ValueError: errors_overflow_gcd_min=math.gcd(-9223372036854775808, 0)
ValueError: errors_overflow_lcm=math.lcm(9223372036854775807, 2)
ValueError: errors_overflow_factorial=math.factorial(21)
```

- [x] **Step 4: Configure the isolated Debug build and verify the suite is red**

Run:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
python run_tests.py --filter "stdlib/math/*.ms"
```

Expected: existing project builds succeed; every math positive script exits 1 because global `math` is undefined, and negative fixtures fail their expected category checks. Record the first diagnostic. Do not add a placeholder global.

- [x] **Step 5: Commit the failing acceptance fixtures**

```bash
git add tests/ms/stdlib/math
git commit -m "✅ test(math): add task 21 acceptance fixtures"
```

### Task 2: Register the module, constants, rounding, and absolute value

**Files:**
- Create: `stdlib/ms_std_math.{c,h}`
- Modify: `stdlib/ms_stdlib.c`, `CMakeLists.txt`
- Test: `tests/ms/stdlib/math/{module,constants,round_abs}.ms`, type errors

- [x] **Step 1: Add the self-contained public registration header**

```c
#ifndef MSLANG_STDLIB_MS_STD_MATH_H_
#define MSLANG_STDLIB_MS_STD_MATH_H_

#include <mslang/mslang.h>

MsResult msStdMathRegister(MsState* L);

#endif  // MSLANG_STDLIB_MS_STD_MATH_H_
```

- [x] **Step 2: Implement shared argument helpers and registration**

Use `msTypeOf`, `msAsInt`, and `msAsFloat`; reject every tag except the exact accepted numeric tags. Return `false` after `msRaiseTypeError`. For registration, call `msRegisterModule`, find the module with `msModuleFind`, root it, create and root each constant before `msSetAttr`, bind global `math`, then restore the saved root depth on every exit. Use these exact constants:

```c
#define MS_MATH_PI 3.14159265358979323846
#define MS_MATH_E 2.71828182845904523536

struct MsMathConstDef {
  const char* name;
  double value;
};

static const struct MsMathConstDef msStdMathConsts[] = {
  {"pi", MS_MATH_PI},
  {"e", MS_MATH_E},
  {"inf", INFINITY},
  {"nan", NAN},
};
```

The module definition is `{ "math", "mathematical functions and constants", msStdMathMethods }`. Register only implemented methods at this stage, add the source to `MSLANG_SOURCES`, and call `msStdMathRegister` after `msStringsRegister` while propagating non-`MS_OK` results.

- [x] **Step 3: Implement floor, ceil, trunc, and abs**

For each rounding function, require exactly one argument and a non-NULL argv. Return `argv[0]` for int input; otherwise call the matching C11 function and box with `msNewFloat`. For int abs, reject `INT64_MIN` with `msRaiseValueError(L, "math.abs() result overflows int64")`; negate only other negative values. Float abs calls `fabs`.

- [x] **Step 4: Build and run focused green/regression tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/math/module.ms"
python run_tests.py --filter "stdlib/math/constants.ms"
python run_tests.py --filter "stdlib/math/round_abs.ms"
python run_tests.py --filter "stdlib/math/errors_type_floor_bool.ms"
python run_tests.py --filter "stdlib/math/errors_overflow_abs_min.ms"
ctest --test-dir build --output-on-failure
```

Expected: focused fixtures pass; remaining positive math fixtures stay red only for missing functions; all existing CTests pass.

- [x] **Step 5: Commit module registration and numeric basics**

```bash
git add CMakeLists.txt stdlib tests/ms/stdlib/math
git commit -m "✨ feat(math): register constants and rounding functions"
```

### Task 3: Implement powers, exponentials, and logarithms

**Files:**
- Modify: `stdlib/ms_std_math.c`
- Test: `tests/ms/stdlib/math/pow_log.ms` and associated errors

- [x] **Step 1: Implement sqrt, pow, and exp**

Extract all numeric arguments before domain checks. Use these exact guards before C calls:

```c
if (x < 0.0) {
  msRaiseValueError(L, "math.sqrt() domain error");
  return NULL;
}
if ((x == 0.0 and y < 0.0) || (x < 0.0 and y != floor(y))) {
  msRaiseValueError(L, "math.pow() domain error");
  return NULL;
}
```

Box `sqrt(x)`, `pow(x, y)`, and `exp(x)` as floats. Do not inspect `errno` or reject an infinite exp result.

- [x] **Step 2: Implement log, log2, and log10**

Reject `x <= 0.0`. For two-argument log, also reject `base <= 0.0 || base == 1.0`; return `log(x) / log(base)`. One-argument log returns `log(x)`. Reject any other argc with TypeError. Log2/log10 require exactly one argument and use their C11 counterparts.

- [x] **Step 3: Run focused green and complete error-category tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/math/pow_log.ms"
python run_tests.py --filter "stdlib/math/errors_type_*.ms"
python run_tests.py --filter "stdlib/math/errors_value_log*.ms"
python run_tests.py --filter "stdlib/math/errors_value_pow*.ms"
python run_tests.py --filter "stdlib/math/errors_value_sqrt.ms"
```

Expected: all selected tests pass with their declared error category.

- [x] **Step 4: Commit power and logarithm support**

```bash
git add stdlib/ms_std_math.c
git commit -m "✨ feat(math): add powers and logarithms"
```

### Task 4: Implement trigonometry and predicates

**Files:**
- Modify: `stdlib/ms_std_math.c`
- Test: `tests/ms/stdlib/math/{trig,predicates}.ms` and associated errors

- [x] **Step 1: Implement trigonometric wrappers**

Require one numeric argument for `sin`, `cos`, `tan`, `asin`, `acos`, and `atan`, and two for `atan2(y, x)`. Guard asin/acos with:

```c
if (x < -1.0 || x > 1.0) {
  msRaiseValueError(L, "math.%s() domain error", name);
  return NULL;
}
```

Use `atan2(y, x)` in that argument order and box all results with `msNewFloat`.

- [x] **Step 2: Implement special-value predicates**

Require exactly one numeric argument for each predicate, extract through the common double helper, and return `msNewBool` from `isnan(value)`, `isinf(value) != 0`, and `isfinite(value)`. Register the exact script spellings `isNaN`, `isInf`, and `isFinite`.

- [x] **Step 3: Build and run focused tests**

```bash
cmake --build build
python run_tests.py --filter "stdlib/math/trig.ms"
python run_tests.py --filter "stdlib/math/predicates.ms"
python run_tests.py --filter "stdlib/math/errors_value_asin.ms"
python run_tests.py --filter "stdlib/math/errors_value_acos.ms"
python run_tests.py --filter "stdlib/math/errors_type_is_nan_string.ms"
```

Expected: every selected fixture passes, including int predicate inputs and infinities.

- [x] **Step 4: Commit trigonometry and predicates**

```bash
git add stdlib/ms_std_math.c
git commit -m "✨ feat(math): add trigonometry and predicates"
```

### Task 5: Implement int64-safe gcd, lcm, and factorial

**Files:**
- Modify: `stdlib/ms_std_math.c`
- Test: `tests/ms/stdlib/math/int_funcs.ms`, integer type/domain/overflow errors, `gc_pressure.ms`

- [x] **Step 1: Add the unsigned magnitude and gcd helpers**

```c
static uint64_t mathAbsMagnitude(int64_t value) {
  return value < 0 ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;
}

static uint64_t mathGcdMagnitude(uint64_t left, uint64_t right) {
  while (right != 0) {
    uint64_t remainder = left % right;
    left = right;
    right = remainder;
  }
  return left;
}
```

Extract both gcd arguments as int64, compute the unsigned gcd, and reject a result greater than `INT64_MAX` with ValueError before boxing.

- [x] **Step 2: Implement overflow-safe lcm**

Return int zero if either input is zero. Otherwise compute `leftMagnitude / gcd * rightMagnitude`, but before multiplying reject `leftMagnitude / gcd > (uint64_t)INT64_MAX / rightMagnitude`. This check keeps both the uint64 multiplication and the final int64 result representable. Box the non-negative result as int.

- [x] **Step 3: Implement factorial**

Require one int. Raise ValueError for negative input or input greater than 20. Initialize a signed int64 result to one and multiply from 2 through n; the accepted range guarantees no overflow. Register gcd/lcm/factorial with their exact signatures.

- [x] **Step 4: Run integer, GC, full math, and regression suites**

```bash
cmake --build build
python run_tests.py --filter "stdlib/math/int_funcs.ms"
python run_tests.py --filter "stdlib/math/errors_*gcd*.ms"
python run_tests.py --filter "stdlib/math/errors_*lcm*.ms"
python run_tests.py --filter "stdlib/math/errors_*factorial*.ms"
python run_tests.py --filter "stdlib/math/gc_pressure.ms"
python run_tests.py --filter "stdlib/math/*.ms"
python run_tests.py
ctest --test-dir build --output-on-failure
```

Expected: all math fixtures and all pre-existing scripts/CTests pass without root-depth or memory failures.

- [x] **Step 5: Commit integer math support**

```bash
git add stdlib/ms_std_math.c
git commit -m "✨ feat(math): add safe integer functions"
```

### Task 6: Completion records, independent review, and final verification

**Files:**
- Modify: `docs/tasks/21-stdlib-math.md`, `docs/tasks/README.md`, this plan
- Test: complete Debug, Release, shared Debug, and hygiene checks

- [x] **Step 1: Audit acceptance coverage and update records**

Compare every task 21 acceptance item with source and fixtures. Confirm 23 functions and four constants, exact include guard, self-contained header, numeric type rules, pre-call domain checks, no `errno`, uint64 magnitude arithmetic, registration failure propagation, and every negative category. Clarify the task's import wording to match the task 19 global-binding transition and leave full import to task 24. Mark completion only after local tests pass; record actual totals and explicitly leave Linux, macOS, and ASAN unverified.

- [x] **Step 2: Run final Debug, Release, shared, and hygiene checks**

```bash
cmake --build build
ctest --test-dir build --output-on-failure
python run_tests.py
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/release
ctest --test-dir build/release --output-on-failure
python run_tests.py --mslang build/release/mslang.exe
cmake -S . -B build/shared -G Ninja -DCMAKE_BUILD_TYPE=Debug -DMSLANG_BUILD_SHARED=ON
cmake --build build/shared
ctest --test-dir build/shared --output-on-failure
python run_tests.py --mslang build/shared/mslang.exe
python tools/check_build_artifacts.py .
git diff --check
git status --short
```

Expected: every build and test passes; artifact checking passes; status contains only intended source/document changes. Compile `stdlib/ms_std_math.h` standalone with MSVC `/W4 /WX`, directing all outputs into `build/`.

- [x] **Step 3: Perform specification and code review**

Review the complete diff from `931978d`. Check every public name, argc/type branch, NaN/infinity behavior, signed-to-unsigned boundaries, multiplication guards, registration error paths, root restoration, shared exports, and fixture coverage. Fix each in-scope defect with a failing regression first, rerun affected suites, and commit fixes using the prescribed gitmoji format. Run the requested code-review and simplification workflows after the implementation is stable.

- [x] **Step 4: Commit completion records**

```bash
git add docs/tasks docs/superpowers/plans/2026-11-26-task-21-stdlib-math.md
git commit -m "📝 docs(math): complete task 21"
```

- [x] **Step 5: Merge and clean up after verification**

From the main Worktree, confirm it is clean, merge `task-21-stdlib-math` with a non-fast-forward merge commit named `🔧 chore(math): merge task 21`, rerun Debug CTests/scripts and hygiene checks on `main`, then remove the task Worktree and delete the local branch. Do not push to a remote or delete any unrelated branch.

## Actual implementation and verification notes

- Tasks 1–5 used red-green TDD in the isolated Worktree. The initial suite failed 31/31 for the expected missing module behavior. Fixture syntax and type assertions were corrected before implementation where they used unsupported `&&`/`!` or compared `type()` with conversion functions.
- Constants are installed through the internal `msModuleSetAttr` registration helper; public module attributes remain read-only. The helper now restores its own key root on every path.
- Full diff review found no remaining Critical or Important issues. The module exports exactly 23 functions and four constants, and all domain checks precede C math calls without reading `errno`.
- Windows x64 MSVC 14.38.33130 results: static Debug (`/RTC1`), static Release, and shared Debug each built successfully with **18/18 CTests** and **230/230 scripts**. The focused math suite passed **31/31**.
- The new header passed standalone MSVC `/W4 /WX` compilation. `python tools/check_build_artifacts.py .` found no artifacts outside `build/`, and `git diff --check` passed.
- Linux, macOS, and ASAN were not verified on this machine. Individual wrappers do not all have OOM fault-injection coverage; this is a residual test limitation, not a claimed verification result.
- The branch was merged into `main` with `🔧 chore(math): merge task 21`. Post-merge Windows MSVC Debug verification passed **18/18 CTests** and **230/230 scripts**, followed by successful artifact and diff checks. The task branch and Worktree were removed after verification.
