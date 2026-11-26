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

static bool mathArgAsInt64(MsState* L, MsObject* arg, int64_t* out) {
  if (msTypeOf(arg) != MS_TYPE_INT) {
    msRaiseTypeError(L, "math function requires an int");
    return false;
  }
  *out = msAsInt(L, arg);
  return true;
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

static MsObject* msStdMathUnary(MsState* L, int64_t argc, MsObject** argv, const char* name,
    double (*operation)(double)) {
  if (!mathCheckArity(L, argc, argv, 1, name)) {
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  return msNewFloat(L, operation(value));
}

static MsObject* msStdMathExp(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathUnary(L, argc, argv, "exp", exp);
}

static MsObject* msStdMathSqrt(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 1, "sqrt")) {
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  if (value < 0.0) {
    msRaiseValueError(L, "math.sqrt() domain error");
    return NULL;
  }
  return msNewFloat(L, sqrt(value));
}

static MsObject* msStdMathPow(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 2, "pow")) {
    return NULL;
  }
  double base;
  double exponent;
  if (!mathArgAsDouble(L, argv[0], &base) || !mathArgAsDouble(L, argv[1], &exponent)) {
    return NULL;
  }
  if ((base == 0.0 && exponent < 0.0) || (base < 0.0 && exponent != floor(exponent))) {
    msRaiseValueError(L, "math.pow() domain error");
    return NULL;
  }
  return msNewFloat(L, pow(base, exponent));
}

static MsObject* msStdMathLog(MsState* L, int64_t argc, MsObject** argv) {
  if ((argc != 1 && argc != 2) || argv == NULL) {
    msRaiseTypeError(L, "math.log() requires one or two arguments");
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  if (value <= 0.0) {
    msRaiseValueError(L, "math.log() domain error");
    return NULL;
  }
  if (argc == 1) {
    return msNewFloat(L, log(value));
  }
  double base;
  if (!mathArgAsDouble(L, argv[1], &base)) {
    return NULL;
  }
  if (base <= 0.0 || base == 1.0) {
    msRaiseValueError(L, "math.log() invalid base");
    return NULL;
  }
  return msNewFloat(L, log(value) / log(base));
}

static MsObject* msStdMathLogUnary(MsState* L, int64_t argc, MsObject** argv, const char* name,
    double (*operation)(double)) {
  if (!mathCheckArity(L, argc, argv, 1, name)) {
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  if (value <= 0.0) {
    msRaiseValueError(L, "math.%s() domain error", name);
    return NULL;
  }
  return msNewFloat(L, operation(value));
}

static MsObject* msStdMathLog2(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathLogUnary(L, argc, argv, "log2", log2);
}

static MsObject* msStdMathLog10(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathLogUnary(L, argc, argv, "log10", log10);
}

static MsObject* msStdMathSin(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathUnary(L, argc, argv, "sin", sin);
}

static MsObject* msStdMathCos(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathUnary(L, argc, argv, "cos", cos);
}

static MsObject* msStdMathTan(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathUnary(L, argc, argv, "tan", tan);
}

static MsObject* msStdMathAtan(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathUnary(L, argc, argv, "atan", atan);
}

static MsObject* msStdMathInverseTrig(MsState* L, int64_t argc, MsObject** argv, const char* name,
    double (*operation)(double)) {
  if (!mathCheckArity(L, argc, argv, 1, name)) {
    return NULL;
  }
  double value;
  if (!mathArgAsDouble(L, argv[0], &value)) {
    return NULL;
  }
  if (value < -1.0 || value > 1.0) {
    msRaiseValueError(L, "math.%s() domain error", name);
    return NULL;
  }
  return msNewFloat(L, operation(value));
}

static MsObject* msStdMathAsin(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathInverseTrig(L, argc, argv, "asin", asin);
}

static MsObject* msStdMathAcos(MsState* L, int64_t argc, MsObject** argv) {
  return msStdMathInverseTrig(L, argc, argv, "acos", acos);
}

static MsObject* msStdMathAtan2(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 2, "atan2")) {
    return NULL;
  }
  double y;
  double x;
  if (!mathArgAsDouble(L, argv[0], &y) || !mathArgAsDouble(L, argv[1], &x)) {
    return NULL;
  }
  return msNewFloat(L, atan2(y, x));
}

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

static MsObject* msStdMathGcd(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 2, "gcd")) {
    return NULL;
  }
  int64_t left;
  int64_t right;
  if (!mathArgAsInt64(L, argv[0], &left) || !mathArgAsInt64(L, argv[1], &right)) {
    return NULL;
  }
  uint64_t result = mathGcdMagnitude(mathAbsMagnitude(left), mathAbsMagnitude(right));
  if (result > (uint64_t)INT64_MAX) {
    msRaiseValueError(L, "math.gcd() result overflows int64");
    return NULL;
  }
  return msNewInt(L, (int64_t)result);
}

static MsObject* msStdMathLcm(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 2, "lcm")) {
    return NULL;
  }
  int64_t left;
  int64_t right;
  if (!mathArgAsInt64(L, argv[0], &left) || !mathArgAsInt64(L, argv[1], &right)) {
    return NULL;
  }
  if (left == 0 || right == 0) {
    return msNewInt(L, 0);
  }
  uint64_t leftMagnitude = mathAbsMagnitude(left);
  uint64_t rightMagnitude = mathAbsMagnitude(right);
  uint64_t divisor = mathGcdMagnitude(leftMagnitude, rightMagnitude);
  uint64_t quotient = leftMagnitude / divisor;
  if (quotient > (uint64_t)INT64_MAX / rightMagnitude) {
    msRaiseValueError(L, "math.lcm() result overflows int64");
    return NULL;
  }
  return msNewInt(L, (int64_t)(quotient * rightMagnitude));
}

static MsObject* msStdMathFactorial(MsState* L, int64_t argc, MsObject** argv) {
  if (!mathCheckArity(L, argc, argv, 1, "factorial")) {
    return NULL;
  }
  int64_t value;
  if (!mathArgAsInt64(L, argv[0], &value)) {
    return NULL;
  }
  if (value < 0) {
    msRaiseValueError(L, "math.factorial() requires a non-negative int");
    return NULL;
  }
  if (value > 20) {
    msRaiseValueError(L, "math.factorial() result overflows int64");
    return NULL;
  }
  int64_t result = 1;
  for (int64_t i = 2; i <= value; ++i) {
    result *= i;
  }
  return msNewInt(L, result);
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
  {"acos", msStdMathAcos, "acos(x) -> float"},
  {"asin", msStdMathAsin, "asin(x) -> float"},
  {"atan", msStdMathAtan, "atan(x) -> float"},
  {"atan2", msStdMathAtan2, "atan2(y, x) -> float"},
  {"ceil", msStdMathCeil, "ceil(x) -> number"},
  {"cos", msStdMathCos, "cos(x) -> float"},
  {"exp", msStdMathExp, "exp(x) -> float"},
  {"factorial", msStdMathFactorial, "factorial(n) -> int"},
  {"floor", msStdMathFloor, "floor(x) -> number"},
  {"gcd", msStdMathGcd, "gcd(a, b) -> int"},
  {"isFinite", msStdMathIsFinite, "isFinite(x) -> bool"},
  {"isInf", msStdMathIsInf, "isInf(x) -> bool"},
  {"isNaN", msStdMathIsNaN, "isNaN(x) -> bool"},
  {"lcm", msStdMathLcm, "lcm(a, b) -> int"},
  {"log", msStdMathLog, "log(x, base) -> float"},
  {"log10", msStdMathLog10, "log10(x) -> float"},
  {"log2", msStdMathLog2, "log2(x) -> float"},
  {"pow", msStdMathPow, "pow(x, y) -> float"},
  {"sin", msStdMathSin, "sin(x) -> float"},
  {"sqrt", msStdMathSqrt, "sqrt(x) -> float"},
  {"tan", msStdMathTan, "tan(x) -> float"},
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
