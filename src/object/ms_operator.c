#include "object/ms_operator.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

static void msObjectSetOom(MsState* L) {
  L->error = NULL;
  L->errorResult = MS_ERROR_OOM;
}

static struct MsObject* msObjectIntegerOverflow(MsState* L) {
  msRaiseRuntimeError(L, "integer overflow");
  return NULL;
}

static struct MsObject* msObjectDivisionByZero(MsState* L) {
  msRaiseRuntimeError(L, "division by zero");
  return NULL;
}

static struct MsObject* msObjectBinaryTypeError(MsState* L) {
  msRaiseTypeError(L, "unsupported binary operands");
  return NULL;
}

static struct MsObject* msObjectUnaryTypeError(MsState* L) {
  msRaiseTypeError(L, "unsupported unary operand");
  return NULL;
}

static bool msObjectIsNumeric(const struct MsObject* value) {
  MsObjTag tag = msObjectTag(value);
  return tag == MS_TYPE_INT || tag == MS_TYPE_FLOAT;
}

static double msObjectNumericValue(const struct MsObject* value) {
  return msObjectTag(value) == MS_TYPE_INT
      ? (double)msIntWordValue(value)
      : msFloatValue(value);
}

static int msStringCompare(const struct MsString* lhs, const struct MsString* rhs) {
  size_t lhsLen = msStringByteLen(lhs);
  size_t rhsLen = msStringByteLen(rhs);
  size_t commonLen = lhsLen < rhsLen ? lhsLen : rhsLen;
  int compared = commonLen == 0 ? 0 : memcmp(msStringData(lhs), msStringData(rhs), commonLen);
  if (compared != 0) {
    return compared;
  }
  if (lhsLen < rhsLen) {
    return -1;
  }
  if (lhsLen > rhsLen) {
    return 1;
  }
  return 0;
}

static int msObjectCompareIntFloat(int64_t intValue, double floatValue) {
  if (isnan(floatValue)) {
    return MS_OBJECT_COMPARE_UNORDERED;
  }
  if (isinf(floatValue)) {
    return floatValue > 0.0 ? -1 : 1;
  }
  if (floatValue >= 9223372036854775808.0) {
    return -1;
  }
  if (floatValue < -9223372036854775808.0) {
    return 1;
  }
  int64_t truncated = (int64_t)floatValue;
  if (intValue < truncated) {
    return -1;
  }
  if (intValue > truncated) {
    return 1;
  }
  if ((double)truncated == floatValue) {
    return 0;
  }
  return floatValue > 0.0 ? -1 : 1;
}

bool msObjectCompare(const struct MsObject* lhs, const struct MsObject* rhs, int* order) {
  MsObjTag lhsTag = msObjectTag(lhs);
  MsObjTag rhsTag = msObjectTag(rhs);
  if (lhsTag == MS_TYPE_INT && rhsTag == MS_TYPE_INT) {
    int64_t lhsValue = msIntWordValue(lhs);
    int64_t rhsValue = msIntWordValue(rhs);
    *order = lhsValue < rhsValue ? -1 : lhsValue > rhsValue ? 1 : 0;
    return true;
  }
  if ((lhsTag == MS_TYPE_INT || lhsTag == MS_TYPE_FLOAT)
      && (rhsTag == MS_TYPE_INT || rhsTag == MS_TYPE_FLOAT)) {
    if (lhsTag == MS_TYPE_FLOAT && rhsTag == MS_TYPE_FLOAT) {
      double lhsValue = msFloatValue(lhs);
      double rhsValue = msFloatValue(rhs);
      *order = lhsValue < rhsValue ? -1
          : lhsValue > rhsValue ? 1
          : lhsValue == rhsValue ? 0
          : MS_OBJECT_COMPARE_UNORDERED;
    } else if (lhsTag == MS_TYPE_INT) {
      *order = msObjectCompareIntFloat(msIntWordValue(lhs), msFloatValue(rhs));
    } else {
      *order = msObjectCompareIntFloat(msIntWordValue(rhs), msFloatValue(lhs));
      if (*order != MS_OBJECT_COMPARE_UNORDERED) {
        *order = -*order;
      }
    }
    return true;
  }
  if (lhsTag == MS_TYPE_STRING && rhsTag == MS_TYPE_STRING) {
    int comparison = msStringCompare((const struct MsString*)lhs, (const struct MsString*)rhs);
    *order = comparison < 0 ? -1 : comparison > 0 ? 1 : 0;
    return true;
  }
  return false;
}

static struct MsObject* msObjectStringBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs,
    struct MsObject* rhs) {
  const struct MsString* lhsString = (const struct MsString*)lhs;
  const struct MsString* rhsString = (const struct MsString*)rhs;
  if (op == MS_OP_ADD) {
    size_t lhsLen = msStringByteLen(lhsString);
    size_t rhsLen = msStringByteLen(rhsString);
    if (lhsLen > SIZE_MAX - rhsLen || lhsLen + rhsLen == SIZE_MAX) {
      msObjectSetOom(L);
      return NULL;
    }
    size_t len = lhsLen + rhsLen;
    char* buffer = msAlloc(len + 1);
    if (buffer == NULL) {
      msObjectSetOom(L);
      return NULL;
    }
    if (lhsLen > 0) {
      memcpy(buffer, msStringData(lhsString), lhsLen);
    }
    if (rhsLen > 0) {
      memcpy(buffer + lhsLen, msStringData(rhsString), rhsLen);
    }
    struct MsString* result = msStringNew(&L->heap, buffer, len);
    msFree(buffer);
    if (result == NULL) {
      msObjectSetOom(L);
      return NULL;
    }
    return (struct MsObject*)result;
  }

  int compared = msStringCompare(lhsString, rhsString);
  switch (op) {
    case MS_OP_EQ:
      return msNewBool(L, compared == 0);
    case MS_OP_NE:
      return msNewBool(L, compared != 0);
    case MS_OP_LT:
      return msNewBool(L, compared < 0);
    case MS_OP_LE:
      return msNewBool(L, compared <= 0);
    case MS_OP_GT:
      return msNewBool(L, compared > 0);
    case MS_OP_GE:
      return msNewBool(L, compared >= 0);
    default:
      return msObjectBinaryTypeError(L);
  }
}

static struct MsObject* msObjectIntBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs,
    struct MsObject* rhs) {
  int64_t lhsValue = msIntWordValue(lhs);
  int64_t rhsValue = msIntWordValue(rhs);
  switch (op) {
    case MS_OP_ADD:
    case MS_OP_SUB:
    case MS_OP_MUL:
    case MS_OP_POW:
    case MS_OP_SHL:
      return msObjectIntegerOverflow(L);
    case MS_OP_DIV:
      if (rhsValue == 0) {
        return msObjectDivisionByZero(L);
      }
      return msNewFloat(L, (double)lhsValue / (double)rhsValue);
    case MS_OP_FLOORDIV:
    case MS_OP_MOD:
      if (rhsValue == 0) {
        return msObjectDivisionByZero(L);
      }
      return msObjectIntegerOverflow(L);
    case MS_OP_BITAND:
      return msNewInt(L, lhsValue & rhsValue);
    case MS_OP_BITOR:
      return msNewInt(L, lhsValue | rhsValue);
    case MS_OP_BITXOR:
      return msNewInt(L, lhsValue ^ rhsValue);
    case MS_OP_SHR: {
      if (rhsValue < 0 || rhsValue >= 64) {
        msRaiseRuntimeError(L, "invalid shift count");
        return NULL;
      }
      unsigned int count = (unsigned int)rhsValue;
      int64_t shifted = lhsValue >= 0
          ? (int64_t)((uint64_t)lhsValue >> count)
          : -1 - (int64_t)((~(uint64_t)lhsValue) >> count);
      return msNewInt(L, shifted);
    }
    default:
      return msObjectBinaryTypeError(L);
  }
}

static struct MsObject* msObjectNumericBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs,
    struct MsObject* rhs) {
  double lhsValue = msObjectNumericValue(lhs);
  double rhsValue = msObjectNumericValue(rhs);
  double result;
  switch (op) {
    case MS_OP_ADD:
      result = lhsValue + rhsValue;
      break;
    case MS_OP_SUB:
      result = lhsValue - rhsValue;
      break;
    case MS_OP_MUL:
      result = lhsValue * rhsValue;
      break;
    case MS_OP_DIV:
      if (rhsValue == 0.0) {
        return msObjectDivisionByZero(L);
      }
      result = lhsValue / rhsValue;
      break;
    case MS_OP_FLOORDIV:
      if (rhsValue == 0.0) {
        return msObjectDivisionByZero(L);
      }
      result = floor(lhsValue / rhsValue);
      break;
    case MS_OP_MOD:
      if (rhsValue == 0.0) {
        return msObjectDivisionByZero(L);
      }
      result = fmod(lhsValue, rhsValue);
      if (result == 0.0) {
        result = copysign(0.0, rhsValue);
      } else if ((result < 0.0) != (rhsValue < 0.0)) {
        result += rhsValue;
      }
      break;
    case MS_OP_POW:
      result = pow(lhsValue, rhsValue);
      break;
    default:
      return msObjectBinaryTypeError(L);
  }
  return msNewFloat(L, result);
}

static MsMagicId msObjectBinaryMagic(MsOpCode op) {
  switch (op) {
    case MS_OP_ADD: return MS_MAGIC_ADD;
    case MS_OP_SUB: return MS_MAGIC_SUB;
    case MS_OP_MUL: return MS_MAGIC_MUL;
    case MS_OP_DIV: return MS_MAGIC_TRUEDIV;
    case MS_OP_FLOORDIV: return MS_MAGIC_FLOORDIV;
    case MS_OP_MOD: return MS_MAGIC_MOD;
    case MS_OP_POW: return MS_MAGIC_POW;
    case MS_OP_BITAND: return MS_MAGIC_AND;
    case MS_OP_BITOR: return MS_MAGIC_OR;
    case MS_OP_BITXOR: return MS_MAGIC_XOR;
    case MS_OP_SHL: return MS_MAGIC_LSHIFT;
    case MS_OP_SHR: return MS_MAGIC_RSHIFT;
    default: return MS_MAGIC_COUNT;
  }
}

struct MsObject* msObjectBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs, struct MsObject* rhs) {
  if (lhs == NULL || rhs == NULL) {
    return msObjectBinaryTypeError(L);
  }
  if (op == MS_OP_IN && msObjectTag(rhs) == MS_TYPE_INSTANCE) {
    struct MsObject* contains = NULL;
    if (msMagicCall(L, rhs, MS_MAGIC_CONTAINS, 1, &lhs, &contains) != MS_OK) {
      return NULL;
    }
    if (contains != NULL) {
      if (msObjectTag(contains) != MS_TYPE_BOOL) {
        msRaiseTypeError(L, "__contains__() must return bool");
        return NULL;
      }
      return contains;
    }
  }
  if (msObjectTag(lhs) == MS_TYPE_STRING && msObjectTag(rhs) == MS_TYPE_STRING) {
    return msObjectStringBinaryOp(L, op, lhs, rhs);
  }
  if (op == MS_OP_EQ || op == MS_OP_NE) {
    bool result = false;
    MsResult status = op == MS_OP_EQ
        ? msObjectEq(L, lhs, rhs, &result)
        : msObjectNe(L, lhs, rhs, &result);
    if (status != MS_OK) {
      return NULL;
    }
    return msNewBool(L, result);
  }
  if (msObjectTag(lhs) == MS_TYPE_INSTANCE && op >= MS_OP_LT && op <= MS_OP_GE) {
    MsMagicId id = op == MS_OP_LT ? MS_MAGIC_LT
        : op == MS_OP_LE ? MS_MAGIC_LE
        : op == MS_OP_GT ? MS_MAGIC_GT : MS_MAGIC_GE;
    struct MsObject* compared = NULL;
    if (msMagicCall(L, lhs, id, 1, &rhs, &compared) != MS_OK) {
      return NULL;
    }
    if (compared != NULL) {
      if (msObjectTag(compared) != MS_TYPE_BOOL) {
        msRaiseTypeError(L, "%s() must return bool", msStringData(L->magicNames[id]));
        return NULL;
      }
      return compared;
    }
  }
  MsMagicId binaryMagic = msObjectBinaryMagic(op);
  if (msObjectTag(lhs) == MS_TYPE_INSTANCE && binaryMagic != MS_MAGIC_COUNT) {
    struct MsObject* result = NULL;
    if (msMagicCall(L, lhs, binaryMagic, 1, &rhs, &result) != MS_OK) {
      return NULL;
    }
    if (result != NULL) {
      return result;
    }
  }
  if (msObjectTag(lhs) == MS_TYPE_INT && msObjectTag(rhs) == MS_TYPE_INT) {
    return msObjectIntBinaryOp(L, op, lhs, rhs);
  }
  if (msObjectIsNumeric(lhs) && msObjectIsNumeric(rhs)) {
    return msObjectNumericBinaryOp(L, op, lhs, rhs);
  }
  return msObjectBinaryTypeError(L);
}

struct MsObject* msObjectUnaryOp(MsState* L, MsOpCode op, struct MsObject* value) {
  if (value == NULL) {
    return msObjectUnaryTypeError(L);
  }
  if (op == MS_OP_NOT) {
    bool truthy = false;
    if (msObjectTruthy(L, value, &truthy) != MS_OK) {
      return NULL;
    }
    return msNewBool(L, !truthy);
  }
  if (op == MS_OP_ADD && (msObjectTag(value) == MS_TYPE_INT || msObjectTag(value) == MS_TYPE_FLOAT)) {
    return value;
  }
  if (msObjectTag(value) == MS_TYPE_INSTANCE) {
    MsMagicId id = op == MS_OP_NEG ? MS_MAGIC_NEG
        : op == MS_OP_INVERT ? MS_MAGIC_INVERT
        : op == MS_OP_ADD ? MS_MAGIC_POS : MS_MAGIC_COUNT;
    if (id != MS_MAGIC_COUNT) {
      struct MsObject* result = NULL;
      if (msMagicCall(L, value, id, 0, NULL, &result) != MS_OK) {
        return NULL;
      }
      if (result != NULL) {
        return result;
      }
    }
  }
  if (msObjectTag(value) == MS_TYPE_FLOAT && op == MS_OP_NEG) {
    return msNewFloat(L, -msFloatValue(value));
  }
  if (msObjectTag(value) == MS_TYPE_INT) {
    if (op == MS_OP_NEG) {
      return msObjectIntegerOverflow(L);
    }
    if (op == MS_OP_INVERT) {
      return msNewInt(L, ~msIntWordValue(value));
    }
  }
  return msObjectUnaryTypeError(L);
}
