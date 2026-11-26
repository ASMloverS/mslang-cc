#include "stdlib/ms_std_math.h"

#include <math.h>
#include <stddef.h>
#include <stdint.h>

#define MS_TYPE_NIL MS_INTERNAL_TYPE_NIL
#define MS_TYPE_BOOL MS_INTERNAL_TYPE_BOOL
#define MS_TYPE_INT MS_INTERNAL_TYPE_INT
#define MS_TYPE_FLOAT MS_INTERNAL_TYPE_FLOAT
#define MS_TYPE_LIST MS_INTERNAL_TYPE_LIST
#define MS_TYPE_DICT MS_INTERNAL_TYPE_DICT
#define MS_TYPE_FUNCTION MS_INTERNAL_TYPE_FUNCTION
#define MS_TYPE_CLASS MS_INTERNAL_TYPE_CLASS
#define MS_TYPE_INSTANCE MS_INTERNAL_TYPE_INSTANCE
#define MS_TYPE_MODULE MS_INTERNAL_TYPE_MODULE
#define MS_TYPE_C_FUNCTION MS_INTERNAL_TYPE_C_FUNCTION
#include "gc/ms_gc.h"
#include "object/ms_module.h"
#include "vm/ms_state_internal.h"
#undef MS_TYPE_MODULE
#undef MS_TYPE_C_FUNCTION
#undef MS_TYPE_INSTANCE
#undef MS_TYPE_CLASS
#undef MS_TYPE_FUNCTION
#undef MS_TYPE_DICT
#undef MS_TYPE_LIST
#undef MS_TYPE_FLOAT
#undef MS_TYPE_INT
#undef MS_TYPE_BOOL
#undef MS_TYPE_NIL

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

static bool mathCheckArity(MsState* L, int64_t argc, MsObject** argv, int64_t expected, const char* name) {
  if (argc == expected && argv != NULL) {
    return true;
  }
  msRaiseTypeError(L, "math.%s() requires exactly %lld argument(s)", name, (long long)expected);
  return false;
}

static bool mathArgAsDouble(MsState* L, MsObject* arg, double* out) {
  MsTypeTag tag = msTypeOf(arg);
  if (tag == MS_TYPE_INT) {
    *out = (double)msAsInt(L, arg);
    return true;
  }
  if (tag == MS_TYPE_FLOAT) {
    *out = msAsFloat(L, arg);
    return true;
  }
  msRaiseTypeError(L, "math function requires an int or float");
  return false;
}

static MsObject* msStdMathRound(MsState* L, int64_t argc, MsObject** argv, const char* name,
    double (*operation)(double)) {
  if (!mathCheckArity(L, argc, argv, 1, name)) {
    return NULL;
  }
  if (msTypeOf(argv[0]) == MS_TYPE_INT) {
    return argv[0];
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  return msNewFloat(L, operation(value));
}

static MsObject* msStdMathFloor(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathRound(L, argc, argv, "floor", floor);
}

static MsObject* msStdMathCeil(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathRound(L, argc, argv, "ceil", ceil);
}

static MsObject* msStdMathTrunc(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathRound(L, argc, argv, "trunc", trunc);
}

static MsObject* msStdMathAbs(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 1, "abs")) {
    return NULL;
  }
  if (msTypeOf(argv[0]) == MS_TYPE_INT) {
    int64_t value = msAsInt(L, argv[0]);
    if (value == INT64_MIN) {
      msRaiseValueError(L, "math.abs() result overflows int64");
      return NULL;
    }
    return msNewInt(L, value < 0 ? -value : value);
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  return msNewFloat(L, fabs(value));
}

static MsObject* msStdMathPredicate(MsState* L, int64_t argc, MsObject** argv, const char* name, int kind) {
  if (!mathCheckArity(L, argc, argv, 1, name)) {
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  bool result = kind == 0 ? isnan(value) : (kind == 1 ? isinf(value) != 0 : isfinite(value));
  return msNewBool(L, result);
}

static MsObject* msStdMathIsNaN(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathPredicate(L, argc, argv, "isNaN", 0);
}

static MsObject* msStdMathIsInf(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathPredicate(L, argc, argv, "isInf", 1);
}

static MsObject* msStdMathIsFinite(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathPredicate(L, argc, argv, "isFinite", 2);
}

static const MsMethodDef msStdMathMethods[] = {
  {"abs", msStdMathAbs, "abs(x) -> number"},
  {"ceil", msStdMathCeil, "ceil(x) -> number"},
  {"floor", msStdMathFloor, "floor(x) -> number"},
  {"isFinite", msStdMathIsFinite, "isFinite(x) -> bool"},
  {"isInf", msStdMathIsInf, "isInf(x) -> bool"},
  {"isNaN", msStdMathIsNaN, "isNaN(x) -> bool"},
  {"trunc", msStdMathTrunc, "trunc(x) -> number"},
  {NULL, NULL, NULL},
};

static const MsModuleDef msStdMathModuleDef = {
  "math", "mathematical functions and constants", msStdMathMethods,
};

MsResult msStdMathRegister(MsState* L) {
  MsResult result = msRegisterModule(L, &msStdMathModuleDef);
  if (result != MS_OK) {
    return result;
  }
  MsObject* module = msModuleFind(L, "math");
  if (module == NULL) {
    if (msStateErrorResult(L) == MS_OK) {
      msRaiseRuntimeError(L, "registered module 'math' is missing");
    }
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  result = msGcRootPush(L, module);
  for (size_t i = 0; result == MS_OK && i < sizeof(msStdMathConsts) / sizeof(msStdMathConsts[0]); ++i) {
    MsObject* value = msNewFloat(L, msStdMathConsts[i].value);
    if (value == NULL) {
      result = msStateErrorResult(L);
      break;
    }
    result = msGcRootPush(L, value);
    if (result == MS_OK) {
      result = msModuleSetAttr(L, (struct MsModule*)module, msStdMathConsts[i].name, value);
      msGcRootPop(L);
    }
  }
  if (result == MS_OK) {
    msSetGlobal(L, "math", module);
    result = msStateErrorResult(L);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}
