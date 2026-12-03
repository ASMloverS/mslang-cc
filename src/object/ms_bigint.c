#include "object/ms_bigint.h"

#include <math.h>
#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_exception.h"
#include "vm/ms_state_internal.h"

_Static_assert(offsetof(struct MsInt, repr) == offsetof(struct MsBigInt, repr),
    "integer representations must share their repr offset");

struct MsIntView {
  int sign;
  size_t len;
  const uint32_t* limbs;
  uint32_t wordLimbs[2];
};

static void msBigintZeroDivision(MsState* L) {
  msRaiseRuntimeError(L, "ZeroDivisionError: division by zero");
}

static void msBigintOverflow(MsState* L, const char* message) {
  msRaiseRuntimeError(L, "OverflowError: %s", message);
}

static void msBigintNegativeShift(MsState* L) {
  msRaiseValueError(L, "negative shift count");
}

static int msBigintClz32(uint32_t value) {
  int count = 0;
  for (uint32_t bit = UINT32_C(0x80000000); (value & bit) == 0; bit >>= 1) {
    ++count;
  }
  return count;
}

static int msBigintBits64(uint64_t value) {
  int bits = 0;
  while (value != 0) {
    ++bits;
    value >>= 1;
  }
  return bits;
}

static size_t msBigintTrimmedLen(const uint32_t* limbs, size_t len) {
  while (len > 0 && limbs[len - 1] == 0) {
    --len;
  }
  return len;
}

static void msBigintView(const struct MsObject* obj, struct MsIntView* out) {
  MS_ASSERT(obj != NULL && msObjectTag(obj) == MS_TYPE_INT);
  *out = (struct MsIntView){.sign = 0, .len = 0, .limbs = NULL, .wordLimbs = {0, 0}};
  if (msIntIsBig(obj)) {
    const struct MsBigInt* big = (const struct MsBigInt*)obj;
    MS_ASSERT(big->repr == MS_INT_BIG && big->sign != 0 && big->len >= 2);
    MS_ASSERT(big->len <= big->cap && big->limbs[big->len - 1] != 0);
    out->sign = big->sign;
    out->len = big->len;
    out->limbs = big->limbs;
    return;
  }
  int64_t value = msIntWordValue(obj);
  uint64_t magnitude = value < 0 ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;
  out->wordLimbs[0] = (uint32_t)magnitude;
  out->wordLimbs[1] = (uint32_t)(magnitude >> 32);
  out->limbs = out->wordLimbs;
  out->len = out->wordLimbs[1] != 0 ? 2 : out->wordLimbs[0] != 0 ? 1 : 0;
  out->sign = value < 0 ? -1 : value > 0 ? 1 : 0;
}

static int msBigintMagCompare(const uint32_t* a, size_t aLen, const uint32_t* b, size_t bLen) {
  if (aLen < bLen) {
    return -1;
  }
  if (aLen > bLen) {
    return 1;
  }
  for (size_t i = aLen; i-- > 0;) {
    if (a[i] < b[i]) {
      return -1;
    }
    if (a[i] > b[i]) {
      return 1;
    }
  }
  return 0;
}

static size_t msBigintMagAdd(const uint32_t* a, size_t aLen, const uint32_t* b, size_t bLen,
    uint32_t* out) {
  size_t len = aLen > bLen ? aLen : bLen;
  uint64_t carry = 0;
  for (size_t i = 0; i < len; ++i) {
    uint64_t sum = carry;
    if (i < aLen) {
      sum += a[i];
    }
    if (i < bLen) {
      sum += b[i];
    }
    out[i] = (uint32_t)sum;
    carry = sum >> 32;
  }
  out[len] = (uint32_t)carry;
  return len + (carry != 0 ? 1u : 0u);
}

static size_t msBigintMagSub(const uint32_t* a, size_t aLen, const uint32_t* b, size_t bLen,
    uint32_t* out) {
  MS_ASSERT(msBigintMagCompare(a, aLen, b, bLen) >= 0);
  uint64_t borrow = 0;
  for (size_t i = 0; i < aLen; ++i) {
    uint64_t subtrahend = (i < bLen ? b[i] : 0u) + borrow;
    uint64_t value = a[i];
    out[i] = (uint32_t)(value - subtrahend);
    borrow = value < subtrahend;
  }
  MS_ASSERT(borrow == 0);
  return msBigintTrimmedLen(out, aLen);
}

static bool msBigintFitsWord(const struct MsBigInt* big) {
  if (big->len < 2) {
    return true;
  }
  if (big->len > 2) {
    return false;
  }
  if (big->sign >= 0) {
    return big->limbs[1] < UINT32_C(0x80000000);
  }
  return big->limbs[1] < UINT32_C(0x80000000)
      || (big->limbs[1] == UINT32_C(0x80000000) && big->limbs[0] == 0);
}

static int64_t msBigintWordValue(const struct MsBigInt* big) {
  uint64_t magnitude = (uint64_t)big->limbs[0];
  if (big->len > 1) {
    magnitude |= (uint64_t)big->limbs[1] << 32;
  }
  if (big->sign < 0) {
    if (magnitude == UINT64_C(0x8000000000000000)) {
      return INT64_MIN;
    }
    return -(int64_t)magnitude;
  }
  return (int64_t)magnitude;
}

static struct MsObject* msBigintAlloc(MsState* L, int sign, size_t cap) {
  if (cap == 0) {
    cap = 1;
  }
  if (cap > (SIZE_MAX - sizeof(struct MsBigInt)) / sizeof(uint32_t)) {
    msStateSetOom(L);
    return NULL;
  }
  size_t size = sizeof(struct MsBigInt) + cap * sizeof(uint32_t);
  struct MsBigInt* big = (struct MsBigInt*)msObjectAlloc(&L->heap, MS_TYPE_INT, size);
  if (big == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  big->repr = MS_INT_BIG;
  big->sign = sign;
  big->len = 0;
  big->cap = cap;
  memset(big->limbs, 0, cap * sizeof(uint32_t));
  if (msVmRootPush(L, (struct MsObject*)big) != MS_OK) {
    msObjectFree(&L->heap, (struct MsObject*)big);
    return NULL;
  }
  return (struct MsObject*)big;
}

static struct MsObject* msBigintNormalizeRooted(MsState* L, struct MsBigInt* big) {
  big->len = msBigintTrimmedLen(big->limbs, big->len);
  if (big->len == 0) {
    big->sign = 0;
  }
  if (!msBigintFitsWord(big)) {
    MS_ASSERT(big->len >= 2 && big->sign != 0);
    return (struct MsObject*)big;
  }
  int64_t value = big->len == 0 ? 0 : msBigintWordValue(big);
  struct MsObject* word = (struct MsObject*)msIntNew(&L->heap, value);
  if (word == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  msObjectFree(&L->heap, (struct MsObject*)big);
  return word;
}

static struct MsObject* msBigintFinish(MsState* L, struct MsObject* object) {
  if (object == NULL) {
    return NULL;
  }
  struct MsObject* result = msBigintNormalizeRooted(L, (struct MsBigInt*)object);
  msVmRootPop(L);
  return result;
}

static struct MsObject* msBigintAddValues(MsState* L, const struct MsIntView* a,
    const struct MsIntView* b) {
  size_t cap = (a->len > b->len ? a->len : b->len) + 1;
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, 0, cap);
  if (result == NULL) {
    return NULL;
  }
  if (a->sign == 0 || b->sign == 0 || a->sign == b->sign) {
    result->sign = a->sign != 0 ? a->sign : b->sign;
    result->len = msBigintMagAdd(a->limbs, a->len, b->limbs, b->len, result->limbs);
  } else {
    int comparison = msBigintMagCompare(a->limbs, a->len, b->limbs, b->len);
    if (comparison == 0) {
      result->sign = 0;
      result->len = 0;
    } else if (comparison > 0) {
      result->sign = a->sign;
      result->len = msBigintMagSub(a->limbs, a->len, b->limbs, b->len, result->limbs);
    } else {
      result->sign = b->sign;
      result->len = msBigintMagSub(b->limbs, b->len, a->limbs, a->len, result->limbs);
    }
  }
  return msBigintFinish(L, (struct MsObject*)result);
}

struct MsObject* msIntAdd(MsState* L, struct MsObject* a, struct MsObject* b) {
  if (msIntIsWord(a) && msIntIsWord(b)) {
    int64_t left = msIntWordValue(a);
    int64_t right = msIntWordValue(b);
    if (!((right > 0 && left > INT64_MAX - right) || (right < 0 && left < INT64_MIN - right))) {
      return msNewInt(L, left + right);
    }
  }
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  return msBigintAddValues(L, &left, &right);
}

struct MsObject* msIntSub(MsState* L, struct MsObject* a, struct MsObject* b) {
  if (msIntIsWord(a) && msIntIsWord(b)) {
    int64_t left = msIntWordValue(a);
    int64_t right = msIntWordValue(b);
    if (!((right > 0 && left < INT64_MIN + right) || (right < 0 && left > INT64_MAX + right))) {
      return msNewInt(L, left - right);
    }
  }
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  right.sign = -right.sign;
  return msBigintAddValues(L, &left, &right);
}

static bool msBigintWordMul(int64_t a, int64_t b, int64_t* out) {
  if (a == 0 || b == 0) {
    *out = 0;
    return true;
  }
  if ((a == -1 && b == INT64_MIN) || (b == -1 && a == INT64_MIN)) {
    return false;
  }
  if ((a > 0 && b > 0 && a > INT64_MAX / b)
      || (a > 0 && b < 0 && b < INT64_MIN / a)
      || (a < 0 && b > 0 && a < INT64_MIN / b)
      || (a < 0 && b < 0 && a < INT64_MAX / b)) {
    return false;
  }
  *out = a * b;
  return true;
}

struct MsObject* msIntMul(MsState* L, struct MsObject* a, struct MsObject* b) {
  if (msIntIsWord(a) && msIntIsWord(b)) {
    int64_t value = 0;
    if (msBigintWordMul(msIntWordValue(a), msIntWordValue(b), &value)) {
      return msNewInt(L, value);
    }
  }
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  if (left.len == 0 || right.len == 0) {
    return msNewInt(L, 0);
  }
  if (left.len > SIZE_MAX - right.len) {
    msStateSetOom(L);
    return NULL;
  }
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, left.sign * right.sign,
      left.len + right.len);
  if (result == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < left.len; ++i) {
    uint64_t carry = 0;
    for (size_t j = 0; j < right.len; ++j) {
      uint64_t value = (uint64_t)left.limbs[i] * right.limbs[j] + result->limbs[i + j] + carry;
      result->limbs[i + j] = (uint32_t)value;
      carry = value >> 32;
    }
    size_t index = i + right.len;
    while (carry != 0) {
      uint64_t value = (uint64_t)result->limbs[index] + carry;
      result->limbs[index] = (uint32_t)value;
      carry = value >> 32;
      ++index;
    }
  }
  result->len = left.len + right.len;
  return msBigintFinish(L, (struct MsObject*)result);
}

static struct MsObject* msBigintCopy(MsState* L, const struct MsIntView* view, int sign) {
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, sign, view->len == 0 ? 1 : view->len);
  if (result == NULL) {
    return NULL;
  }
  if (view->len > 0) {
    memcpy(result->limbs, view->limbs, view->len * sizeof(uint32_t));
  }
  result->len = view->len;
  return msBigintFinish(L, (struct MsObject*)result);
}

struct MsObject* msIntNeg(MsState* L, struct MsObject* a) {
  if (msIntIsWord(a)) {
    int64_t value = msIntWordValue(a);
    if (value != INT64_MIN) {
      return msNewInt(L, -value);
    }
  }
  struct MsIntView view;
  msBigintView(a, &view);
  return msBigintCopy(L, &view, -view.sign);
}

struct MsObject* msIntAbs(MsState* L, struct MsObject* a) {
  if (msIntIsWord(a)) {
    int64_t value = msIntWordValue(a);
    if (value >= 0) {
      return a;
    }
    if (value != INT64_MIN) {
      return msNewInt(L, -value);
    }
  }
  struct MsIntView view;
  msBigintView(a, &view);
  return msBigintCopy(L, &view, view.sign == 0 ? 0 : 1);
}

int msIntCompare(const struct MsObject* a, const struct MsObject* b) {
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  if (left.sign < right.sign) {
    return -1;
  }
  if (left.sign > right.sign) {
    return 1;
  }
  int comparison = msBigintMagCompare(left.limbs, left.len, right.limbs, right.len);
  return left.sign < 0 ? -comparison : comparison;
}

bool msIntToInt64Checked(const struct MsObject* obj, int64_t* out) {
  if (msIntIsWord(obj)) {
    *out = msIntWordValue(obj);
    return true;
  }
  const struct MsBigInt* big = (const struct MsBigInt*)obj;
  if (!msBigintFitsWord(big)) {
    return false;
  }
  *out = msBigintWordValue(big);
  return true;
}

static bool msBigintMagDivModSmall(const uint32_t* a, size_t aLen, uint32_t divisor,
    uint32_t* quotient, uint32_t* remainder) {
  uint64_t current = 0;
  for (size_t i = aLen; i-- > 0;) {
    current = (current << 32) | a[i];
    quotient[i] = (uint32_t)(current / divisor);
    current %= divisor;
  }
  *remainder = (uint32_t)current;
  return true;
}

static void msBigintNormalizeForDivision(const uint32_t* source, size_t len, unsigned int shift,
    uint32_t* target, bool extraLimb) {
  size_t targetLen = len + (extraLimb ? 1u : 0u);
  if (shift == 0) {
    if (len > 0) {
      memcpy(target, source, len * sizeof(uint32_t));
    }
    if (extraLimb) {
      target[len] = 0;
    }
    return;
  }
  for (size_t i = 0; i < targetLen; ++i) {
    uint32_t low = i < len ? source[i] << shift : 0u;
    uint32_t high = i > 0 && i - 1 < len ? source[i - 1] >> (32 - shift) : 0u;
    target[i] = low | high;
  }
}

static bool msBigintMagDivMod(MsState* L, const uint32_t* a, size_t aLen,
    const uint32_t* b, size_t bLen, uint32_t* quotient, uint32_t* remainder) {
  MS_ASSERT(aLen >= bLen && bLen > 0 && b[bLen - 1] != 0);
  memset(quotient, 0, aLen * sizeof(uint32_t));
  if (bLen == 1) {
    return msBigintMagDivModSmall(a, aLen, b[0], quotient, remainder);
  }
  if (aLen == SIZE_MAX || bLen > SIZE_MAX / sizeof(uint32_t)
      || aLen + 1 > SIZE_MAX / sizeof(uint32_t)) {
    msStateSetOom(L);
    return false;
  }
  uint32_t* u = (uint32_t*)msAlloc((aLen + 1) * sizeof(uint32_t));
  if (u == NULL) {
    msStateSetOom(L);
    return false;
  }
  uint32_t* v = (uint32_t*)msAlloc(bLen * sizeof(uint32_t));
  if (v == NULL) {
    msFree(u);
    msStateSetOom(L);
    return false;
  }
  unsigned int shift = (unsigned int)msBigintClz32(b[bLen - 1]);
  msBigintNormalizeForDivision(a, aLen, shift, u, true);
  msBigintNormalizeForDivision(b, bLen, shift, v, false);
  size_t m = aLen - bLen;
  const uint64_t base = UINT64_C(0x100000000);
  for (size_t cursor = m + 1; cursor-- > 0;) {
    size_t j = cursor;
    uint64_t numerator = ((uint64_t)u[j + bLen] << 32) | u[j + bLen - 1];
    uint64_t qhat = numerator / v[bLen - 1];
    uint64_t rhat = numerator % v[bLen - 1];
    while (qhat >= base
        || qhat * v[bLen - 2] > ((rhat << 32) | u[j + bLen - 2])) {
      --qhat;
      rhat += v[bLen - 1];
      if (rhat >= base) {
        break;
      }
    }
    uint64_t carry = 0;
    uint64_t borrow = 0;
    for (size_t i = 0; i < bLen; ++i) {
      uint64_t product = qhat * v[i] + carry;
      carry = product >> 32;
      int64_t difference = (int64_t)u[j + i] - (int64_t)(uint32_t)product - (int64_t)borrow;
      if (difference < 0) {
        u[j + i] = (uint32_t)(difference + (int64_t)base);
        borrow = 1;
      } else {
        u[j + i] = (uint32_t)difference;
        borrow = 0;
      }
    }
    int64_t difference = (int64_t)u[j + bLen] - (int64_t)carry - (int64_t)borrow;
    bool negative = difference < 0;
    u[j + bLen] = (uint32_t)(negative ? difference + (int64_t)base : difference);
    if (negative) {
      --qhat;
      uint64_t addCarry = 0;
      for (size_t i = 0; i < bLen; ++i) {
        uint64_t sum = (uint64_t)u[j + i] + v[i] + addCarry;
        u[j + i] = (uint32_t)sum;
        addCarry = sum >> 32;
      }
      u[j + bLen] = (uint32_t)((uint64_t)u[j + bLen] + addCarry);
    }
    quotient[j] = (uint32_t)qhat;
  }
  for (size_t i = 0; i < bLen; ++i) {
    uint32_t low = u[i] >> shift;
    uint32_t high = shift != 0 && i + 1 < bLen ? u[i + 1] << (32 - shift) : 0u;
    remainder[i] = low | high;
  }
  msFree(v);
  msFree(u);
  return true;
}

static void msBigintMagAddOne(struct MsBigInt* value) {
  size_t i = 0;
  uint64_t carry = 1;
  while (carry != 0 && i < value->len) {
    uint64_t sum = (uint64_t)value->limbs[i] + carry;
    value->limbs[i++] = (uint32_t)sum;
    carry = sum >> 32;
  }
  if (carry != 0) {
    MS_ASSERT(value->len < value->cap);
    value->limbs[value->len++] = (uint32_t)carry;
  }
  if (value->len == 0) {
    value->limbs[0] = 1;
    value->len = 1;
  }
}

MsResult msIntDivMod(MsState* L, struct MsObject* a, struct MsObject* b,
    struct MsObject** outQ, struct MsObject** outR) {
  *outQ = NULL;
  *outR = NULL;
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  if (right.len == 0) {
    msBigintZeroDivision(L);
    return MS_ERROR_RUNTIME;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsBigInt* quotient = (struct MsBigInt*)msBigintAlloc(L, left.sign * right.sign,
      left.len == 0 ? 1 : left.len);
  if (quotient == NULL) {
    return MS_ERROR_OOM;
  }
  struct MsBigInt* remainder = (struct MsBigInt*)msBigintAlloc(L, left.sign,
      right.len == 0 ? 1 : right.len);
  if (remainder == NULL) {
    while (L->gc.rootCount > rootDepth) {
      msVmRootPop(L);
    }
    return MS_ERROR_OOM;
  }
  bool success = true;
  if (left.len < right.len) {
    if (left.len > 0) {
      memcpy(remainder->limbs, left.limbs, left.len * sizeof(uint32_t));
    }
    remainder->len = left.len;
  } else {
    quotient->len = left.len;
    remainder->len = right.len;
    success = msBigintMagDivMod(L, left.limbs, left.len, right.limbs, right.len,
        quotient->limbs, remainder->limbs);
  }
  quotient->len = msBigintTrimmedLen(quotient->limbs, quotient->len);
  remainder->len = msBigintTrimmedLen(remainder->limbs, remainder->len);
  if (success && remainder->len != 0 && left.sign != right.sign) {
    msBigintMagAddOne(quotient);
    remainder->len = msBigintMagSub(right.limbs, right.len, remainder->limbs, remainder->len,
        remainder->limbs);
    remainder->sign = right.sign;
  }
  struct MsObject* q = NULL;
  struct MsObject* r = NULL;
  if (success) {
    q = msBigintNormalizeRooted(L, quotient);
    if (q != NULL) {
      L->gc.roots[rootDepth] = q;
      r = msBigintNormalizeRooted(L, remainder);
      if (r != NULL) {
        L->gc.roots[rootDepth + 1] = r;
      }
    }
  }
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
  if (!success || q == NULL || r == NULL) {
    return msStateErrorResult(L) == MS_OK ? MS_ERROR_RUNTIME : msStateErrorResult(L);
  }
  *outQ = q;
  *outR = r;
  return MS_OK;
}

struct MsObject* msIntFloorDiv(MsState* L, struct MsObject* a, struct MsObject* b) {
  struct MsObject* quotient = NULL;
  struct MsObject* remainder = NULL;
  return msIntDivMod(L, a, b, &quotient, &remainder) == MS_OK ? quotient : NULL;
}

struct MsObject* msIntMod(MsState* L, struct MsObject* a, struct MsObject* b) {
  struct MsObject* quotient = NULL;
  struct MsObject* remainder = NULL;
  return msIntDivMod(L, a, b, &quotient, &remainder) == MS_OK ? remainder : NULL;
}

static size_t msBigintBitLen(const struct MsIntView* view) {
  if (view->len == 0) {
    return 0;
  }
  return (view->len - 1) * 32 + (size_t)(32 - msBigintClz32(view->limbs[view->len - 1]));
}

static uint64_t msBigintGetBits(const struct MsIntView* view, size_t start, unsigned int count) {
  uint64_t result = 0;
  for (unsigned int i = 0; i < count; ++i) {
    size_t position = start + i;
    size_t limb = position / 32;
    if (limb < view->len && ((view->limbs[limb] >> (position % 32)) & 1u) != 0) {
      result |= UINT64_C(1) << i;
    }
  }
  return result;
}

static bool msBigintAnyLowerBits(const uint32_t* limbs, size_t len, size_t count) {
  size_t fullLimbs = count / 32;
  if (fullLimbs > len) {
    fullLimbs = len;
  }
  for (size_t i = 0; i < fullLimbs; ++i) {
    if (limbs[i] != 0) {
      return true;
    }
  }
  unsigned int remaining = (unsigned int)(count % 32);
  if (remaining != 0 && fullLimbs < len) {
    uint32_t mask = (UINT32_C(1) << remaining) - 1;
    if ((limbs[fullLimbs] & mask) != 0) {
      return true;
    }
  }
  return false;
}

static int msBigintCompareAbsWord(const struct MsIntView* view, uint64_t magnitude) {
  uint32_t limbs[2] = {(uint32_t)magnitude, (uint32_t)(magnitude >> 32)};
  size_t len = limbs[1] != 0 ? 2 : limbs[0] != 0 ? 1 : 0;
  return msBigintMagCompare(view->limbs, view->len, limbs, len);
}

bool msIntCompareDouble(const struct MsObject* a, double b, int* cmp) {
  *cmp = 0;
  if (isnan(b)) {
    return false;
  }
  struct MsIntView view;
  msBigintView(a, &view);
  if (isinf(b)) {
    *cmp = b > 0.0 ? -1 : 1;
    return true;
  }
  if (b == 0.0) {
    *cmp = view.sign < 0 ? -1 : view.sign > 0 ? 1 : 0;
    return true;
  }
  int doubleSign = signbit(b) ? -1 : 1;
  if (view.sign != doubleSign) {
    *cmp = view.sign < doubleSign ? -1 : 1;
    return true;
  }
  double magnitude = fabs(b);
  int exponent = 0;
  double fraction = frexp(magnitude, &exponent);
  uint64_t significand = (uint64_t)ldexp(fraction, 53);
  int shift = exponent - 53;
  int comparison = 0;
  if (shift < 0) {
    int right = -shift;
    uint64_t integerPart = right >= 64 ? 0 : significand >> right;
    comparison = msBigintCompareAbsWord(&view, integerPart);
    bool fractional = right >= 64 || (significand & ((UINT64_C(1) << right) - 1)) != 0;
    if (comparison == 0 && fractional) {
      comparison = -1;
    }
  } else {
    size_t intBits = msBigintBitLen(&view);
    int doubleBits = msBigintBits64(significand) + shift;
    if (intBits < (size_t)doubleBits) {
      comparison = -1;
    } else if (intBits > (size_t)doubleBits) {
      comparison = 1;
    } else {
      for (size_t cursor = intBits; cursor-- > 0;) {
        size_t i = cursor;
        unsigned int intBit = (view.limbs[i / 32] >> (i % 32)) & 1u;
        size_t significandBit = i - (size_t)shift;
        unsigned int doubleBit = i < (size_t)shift || significandBit >= 64
            ? 0u : (unsigned int)((significand >> significandBit) & 1u);
        if (intBit < doubleBit) {
          comparison = -1;
          break;
        }
        if (intBit > doubleBit) {
          comparison = 1;
          break;
        }
      }
    }
  }
  *cmp = doubleSign < 0 ? -comparison : comparison;
  return true;
}

uint32_t msIntHash(const struct MsObject* obj) {
  struct MsIntView view;
  msBigintView(obj, &view);
  uint64_t low = view.len > 0 ? view.limbs[0] : 0u;
  if (view.len > 1) {
    low |= (uint64_t)view.limbs[1] << 32;
  }
  if (view.sign < 0) {
    low = 0 - low;
  }
  return msObjectHashMix64(low);
}

double msIntToDouble(const struct MsObject* obj, bool* overflow) {
  *overflow = false;
  if (msIntIsWord(obj)) {
    return (double)msIntWordValue(obj);
  }
  struct MsIntView view;
  msBigintView(obj, &view);
  size_t bitLen = msBigintBitLen(&view);
  if (bitLen > 1024) {
    *overflow = true;
    return view.sign < 0 ? -HUGE_VAL : HUGE_VAL;
  }
  double result = 0.0;
  if (bitLen <= 64) {
    result = (double)msBigintGetBits(&view, 0, (unsigned int)bitLen);
  } else {
    size_t shift = bitLen - 53;
    uint64_t top = msBigintGetBits(&view, shift, 53);
    bool round = msBigintGetBits(&view, shift - 1, 1) != 0;
    bool sticky = msBigintAnyLowerBits(view.limbs, view.len, shift - 1);
    if (round && (sticky || (top & 1u) != 0)) {
      ++top;
    }
    result = ldexp((double)top, (int)shift);
  }
  if (view.sign < 0) {
    result = -result;
  }
  if (isinf(result)) {
    *overflow = true;
  }
  return result;
}

static struct MsObject* msBigintFromShiftedWord(MsState* L, uint64_t significand,
    unsigned int shift, int sign) {
  size_t bitLen = (size_t)msBigintBits64(significand) + shift;
  size_t cap = bitLen / 32 + 1;
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, sign, cap);
  if (result == NULL) {
    return NULL;
  }
  for (unsigned int i = 0; i < 64; ++i) {
    if (((significand >> i) & 1u) != 0) {
      size_t position = (size_t)i + shift;
      result->limbs[position / 32] |= UINT32_C(1) << (position % 32);
    }
  }
  result->len = bitLen == 0 ? 0 : (bitLen - 1) / 32 + 1;
  return msBigintFinish(L, (struct MsObject*)result);
}

MsResult msIntFromDouble(MsState* L, double v, struct MsObject** out) {
  *out = NULL;
  if (isinf(v)) {
    msBigintOverflow(L, "cannot convert float infinity to integer");
    return MS_ERROR_RUNTIME;
  }
  if (isnan(v)) {
    msRaiseValueError(L, "cannot convert float to int");
    return MS_ERROR_RUNTIME;
  }
  if (v >= -9223372036854775808.0 && v < 9223372036854775808.0) {
    *out = msNewInt(L, (int64_t)v);
    return *out == NULL ? MS_ERROR_OOM : MS_OK;
  }
  int sign = signbit(v) ? -1 : 1;
  int exponent = 0;
  double fraction = frexp(fabs(v), &exponent);
  uint64_t significand = (uint64_t)ldexp(fraction, 53);
  int shift = exponent - 53;
  if (shift < 0) {
    int right = -shift;
    uint64_t integerPart = right >= 64 ? 0 : significand >> right;
    int64_t value = integerPart <= (uint64_t)INT64_MAX ? (int64_t)integerPart : INT64_MAX;
    *out = msNewInt(L, sign < 0 ? -value : value);
  } else {
    *out = msBigintFromShiftedWord(L, significand, (unsigned int)shift, sign);
  }
  return *out == NULL ? MS_ERROR_OOM : MS_OK;
}

typedef enum {
  MS_BIGINT_BIT_AND,
  MS_BIGINT_BIT_OR,
  MS_BIGINT_BIT_XOR
} MsBigintBitOp;

static void msBigintTwosComplement(const struct MsIntView* view, uint32_t* out, size_t len) {
  memset(out, 0, len * sizeof(uint32_t));
  if (view->len > 0) {
    memcpy(out, view->limbs, view->len * sizeof(uint32_t));
  }
  if (view->sign < 0) {
    uint64_t carry = 1;
    for (size_t i = 0; i < len; ++i) {
      out[i] = ~out[i];
      uint64_t sum = (uint64_t)out[i] + carry;
      out[i] = (uint32_t)sum;
      carry = sum >> 32;
    }
  }
}

static struct MsObject* msBigintBitwise(MsState* L, struct MsObject* a, struct MsObject* b,
    MsBigintBitOp op) {
  struct MsIntView left;
  msBigintView(a, &left);
  struct MsIntView right;
  msBigintView(b, &right);
  size_t bits = msBigintBitLen(&left);
  size_t rightBits = msBigintBitLen(&right);
  if (rightBits > bits) {
    bits = rightBits;
  }
  size_t len = bits / 32 + 1;
  if (len > SIZE_MAX / (2 * sizeof(uint32_t))) {
    msStateSetOom(L);
    return NULL;
  }
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, 1, len);
  if (result == NULL) {
    return NULL;
  }
  uint32_t* work = (uint32_t*)msAlloc(2 * len * sizeof(uint32_t));
  if (work == NULL) {
    msVmRootPop(L);
    msStateSetOom(L);
    return NULL;
  }
  msBigintTwosComplement(&left, work, len);
  msBigintTwosComplement(&right, work + len, len);
  for (size_t i = 0; i < len; ++i) {
    result->limbs[i] = op == MS_BIGINT_BIT_AND ? work[i] & work[len + i]
        : op == MS_BIGINT_BIT_OR ? work[i] | work[len + i]
                                 : work[i] ^ work[len + i];
  }
  bool negative = (result->limbs[len - 1] & UINT32_C(0x80000000)) != 0;
  result->sign = negative ? -1 : 1;
  if (negative) {
    uint64_t carry = 1;
    for (size_t i = 0; i < len; ++i) {
      result->limbs[i] = ~result->limbs[i];
      uint64_t sum = (uint64_t)result->limbs[i] + carry;
      result->limbs[i] = (uint32_t)sum;
      carry = sum >> 32;
    }
  }
  result->len = len;
  msFree(work);
  return msBigintFinish(L, (struct MsObject*)result);
}

struct MsObject* msIntBitAnd(MsState* L, struct MsObject* a, struct MsObject* b) {
  return msBigintBitwise(L, a, b, MS_BIGINT_BIT_AND);
}

struct MsObject* msIntBitOr(MsState* L, struct MsObject* a, struct MsObject* b) {
  return msBigintBitwise(L, a, b, MS_BIGINT_BIT_OR);
}

struct MsObject* msIntBitXor(MsState* L, struct MsObject* a, struct MsObject* b) {
  return msBigintBitwise(L, a, b, MS_BIGINT_BIT_XOR);
}

struct MsObject* msIntInvert(MsState* L, struct MsObject* a) {
  struct MsObject* negated = msIntNeg(L, a);
  if (negated == NULL) {
    return NULL;
  }
  if (msVmRootPush(L, negated) != MS_OK) {
    return NULL;
  }
  struct MsObject* one = msNewInt(L, 1);
  struct MsObject* result = one == NULL ? NULL : msIntSub(L, negated, one);
  msVmRootPop(L);
  return result;
}

static bool msBigintShiftCount(MsState* L, struct MsObject* count, uint64_t* out) {
  if (msIntIsBig(count)) {
    msBigintOverflow(L, "shift count too large");
    return false;
  }
  int64_t value = msIntWordValue(count);
  if (value < 0) {
    msBigintNegativeShift(L);
    return false;
  }
  *out = (uint64_t)value;
  return true;
}

struct MsObject* msIntShl(MsState* L, struct MsObject* a, struct MsObject* count) {
  uint64_t shift = 0;
  if (!msBigintShiftCount(L, count, &shift)) {
    return NULL;
  }
  struct MsIntView view;
  msBigintView(a, &view);
  if (view.len == 0) {
    return msNewInt(L, 0);
  }
  if (shift > SIZE_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  size_t wordShift = (size_t)shift / 32;
  unsigned int bitShift = (unsigned int)(shift % 32);
  if (wordShift > SIZE_MAX - view.len - 1) {
    msStateSetOom(L);
    return NULL;
  }
  size_t cap = view.len + wordShift + (bitShift != 0 ? 1u : 0u);
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, view.sign, cap);
  if (result == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < view.len; ++i) {
    uint64_t shifted = (uint64_t)view.limbs[i] << bitShift;
    size_t index = i + wordShift;
    result->limbs[index] |= (uint32_t)shifted;
    if (bitShift != 0) {
      result->limbs[index + 1] |= (uint32_t)(shifted >> 32);
    }
  }
  result->len = cap;
  return msBigintFinish(L, (struct MsObject*)result);
}

struct MsObject* msIntShr(MsState* L, struct MsObject* a, struct MsObject* count) {
  uint64_t shift = 0;
  if (!msBigintShiftCount(L, count, &shift)) {
    return NULL;
  }
  struct MsIntView view;
  msBigintView(a, &view);
  size_t bitLen = msBigintBitLen(&view);
  if (shift >= bitLen) {
    return msNewInt(L, view.sign < 0 ? -1 : 0);
  }
  size_t wordShift = (size_t)shift / 32;
  unsigned int bitShift = (unsigned int)(shift % 32);
  size_t len = view.len - wordShift;
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, view.sign, len);
  if (result == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < len; ++i) {
    size_t source = i + wordShift;
    uint32_t low = view.limbs[source] >> bitShift;
    uint32_t high = bitShift != 0 && source + 1 < view.len
        ? view.limbs[source + 1] << (32 - bitShift) : 0u;
    result->limbs[i] = low | high;
  }
  result->len = len;
  if (view.sign < 0 && msBigintAnyLowerBits(view.limbs, view.len, (size_t)shift)) {
    result->len = msBigintTrimmedLen(result->limbs, result->len);
    msBigintMagAddOne(result);
  }
  return msBigintFinish(L, (struct MsObject*)result);
}

struct MsObject* msIntPow(MsState* L, struct MsObject* a, struct MsObject* b) {
  struct MsIntView baseView;
  msBigintView(a, &baseView);
  if (msIntIsBig(b)) {
    struct MsIntView exponent;
    msBigintView(b, &exponent);
    if (baseView.len == 0) {
      if (exponent.sign < 0) {
        msBigintZeroDivision(L);
        return NULL;
      }
      return msNewInt(L, 0);
    }
    if (baseView.len == 1 && baseView.limbs[0] == 1) {
      int sign = baseView.sign < 0 && (exponent.limbs[0] & 1u) != 0 ? -1 : 1;
      return msNewInt(L, sign);
    }
    msBigintOverflow(L, "exponent too large");
    return NULL;
  }
  int64_t exponent = msIntWordValue(b);
  if (exponent < 0) {
    if (baseView.len == 0) {
      msBigintZeroDivision(L);
      return NULL;
    }
    bool overflow = false;
    double base = msIntToDouble(a, &overflow);
    return msNewFloat(L, pow(base, (double)exponent));
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = msNewInt(L, 1);
  if (result == NULL || msVmRootPush(L, result) != MS_OK || msVmRootPush(L, a) != MS_OK) {
    while (L->gc.rootCount > rootDepth) {
      msVmRootPop(L);
    }
    return NULL;
  }
  struct MsObject* base = a;
  uint64_t remaining = (uint64_t)exponent;
  while (remaining != 0) {
    if ((remaining & 1u) != 0) {
      result = msIntMul(L, result, base);
      if (result == NULL || msVmRootPush(L, result) != MS_OK) {
        break;
      }
    }
    remaining >>= 1;
    if (remaining != 0) {
      base = msIntMul(L, base, base);
      if (base == NULL || msVmRootPush(L, base) != MS_OK) {
        result = NULL;
        break;
      }
    }
  }
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
  return result;
}

static int msBigintDigitValue(char digit) {
  if (digit >= '0' && digit <= '9') {
    return digit - '0';
  }
  if (digit >= 'a' && digit <= 'z') {
    return digit - 'a' + 10;
  }
  if (digit >= 'A' && digit <= 'Z') {
    return digit - 'A' + 10;
  }
  return -1;
}

static unsigned int msBigintBaseBits(int base) {
  unsigned int bits = 0;
  while ((1u << (bits + 1)) < (unsigned int)base) {
    ++bits;
  }
  return bits;
}

static bool msBigintIsPowerOfTwo(int base) {
  return base == 2 || base == 4 || base == 8 || base == 16 || base == 32;
}

static unsigned int msBigintBaseLog2(int base) {
  unsigned int bits = 0;
  while ((1u << bits) < (unsigned int)base) {
    ++bits;
  }
  return bits;
}

static void msBigintChunkInfo(int base, uint32_t* chunkBase, unsigned int* chunkDigits) {
  uint32_t value = 1;
  unsigned int digits = 0;
  while (value <= UINT32_MAX / (uint32_t)base) {
    value *= (uint32_t)base;
    ++digits;
  }
  *chunkBase = value;
  *chunkDigits = digits;
}

static bool msBigintMulAddSmall(struct MsBigInt* value, uint32_t multiplier, uint32_t addend) {
  uint64_t carry = addend;
  size_t i = 0;
  for (; i < value->len; ++i) {
    uint64_t product = (uint64_t)value->limbs[i] * multiplier + carry;
    value->limbs[i] = (uint32_t)product;
    carry = product >> 32;
  }
  while (carry != 0) {
    if (i >= value->cap) {
      return false;
    }
    value->limbs[i++] = (uint32_t)carry;
    carry >>= 32;
  }
  value->len = i;
  return true;
}

MsResult msBigintParseDigits(MsState* L, const char* digits, size_t len,
    int base, bool negative, struct MsObject** out) {
  *out = NULL;
  if (digits == NULL || len == 0 || base < 2 || base > 36) {
    msRaiseValueError(L, "invalid integer digits");
    return MS_ERROR_RUNTIME;
  }
  unsigned int maxBits = msBigintBaseBits(base) + 1;
  if (len > (SIZE_MAX - 32) / maxBits) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  size_t cap = (len * maxBits + 31) / 32 + 1;
  struct MsBigInt* result = (struct MsBigInt*)msBigintAlloc(L, negative ? -1 : 1, cap);
  if (result == NULL) {
    return MS_ERROR_OOM;
  }
  if (msBigintIsPowerOfTwo(base)) {
    unsigned int bits = msBigintBaseLog2(base);
    for (size_t i = 0; i < len; ++i) {
      int digit = msBigintDigitValue(digits[len - i - 1]);
      if (digit < 0 || digit >= base) {
        msVmRootPop(L);
        msRaiseValueError(L, "invalid integer digit");
        return MS_ERROR_RUNTIME;
      }
      size_t position = i * bits;
      size_t limb = position / 32;
      unsigned int offset = (unsigned int)(position % 32);
      result->limbs[limb] |= (uint32_t)digit << offset;
      if (offset + bits > 32) {
        result->limbs[limb + 1] |= (uint32_t)digit >> (32 - offset);
      }
    }
    result->len = cap;
  } else {
    uint32_t chunkBase = 0;
    unsigned int chunkDigits = 0;
    msBigintChunkInfo(base, &chunkBase, &chunkDigits);
    size_t offset = 0;
    unsigned int firstDigits = (unsigned int)(len % chunkDigits);
    if (firstDigits == 0) {
      firstDigits = chunkDigits;
    }
    while (offset < len) {
      unsigned int count = offset == 0 ? firstDigits : chunkDigits;
      uint32_t chunk = 0;
      uint32_t multiplier = offset == 0 ? 1 : chunkBase;
      for (unsigned int i = 0; i < count; ++i) {
        int digit = msBigintDigitValue(digits[offset + i]);
        if (digit < 0 || digit >= base) {
          msVmRootPop(L);
          msRaiseValueError(L, "invalid integer digit");
          return MS_ERROR_RUNTIME;
        }
        chunk = chunk * (uint32_t)base + (uint32_t)digit;
      }
      if (!msBigintMulAddSmall(result, multiplier, chunk)) {
        msVmRootPop(L);
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      offset += count;
    }
  }
  *out = msBigintFinish(L, (struct MsObject*)result);
  return *out == NULL ? MS_ERROR_OOM : MS_OK;
}

struct MsObject* msNewIntFromString(MsState* L, const char* text, int64_t base) {
  if (L == NULL) {
    return NULL;
  }
  if (text == NULL || base < 2 || base > 36) {
    msRaiseValueError(L, "invalid integer string or base");
    return NULL;
  }
  bool negative = *text == '-';
  if (negative) {
    ++text;
  }
  size_t len = strlen(text);
  if (len == 0) {
    msRaiseValueError(L, "invalid literal for int()");
    return NULL;
  }
  for (size_t i = 0; i < len; ++i) {
    int digit = msBigintDigitValue(text[i]);
    if (digit < 0 || digit >= base) {
      msRaiseValueError(L, "invalid literal for int()");
      return NULL;
    }
  }
  struct MsObject* result = NULL;
  return msBigintParseDigits(L, text, len, (int)base, negative, &result) == MS_OK ? result : NULL;
}

static MsResult msBigintFormatWord(uint64_t magnitude, int base, struct MsStrBuf* out) {
  static const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  char reversed[64];
  size_t len = 0;
  do {
    reversed[len++] = alphabet[magnitude % (uint64_t)base];
    magnitude /= (uint64_t)base;
  } while (magnitude != 0);
  char text[64];
  for (size_t i = 0; i < len; ++i) {
    text[i] = reversed[len - i - 1];
  }
  return msStrBufPut(out, text, len);
}

MsResult msBigintFormat(const struct MsObject* obj, int base, struct MsStrBuf* out) {
  if (obj == NULL || out == NULL || base < 2 || base > 36) {
    return MS_ERROR_RUNTIME;
  }
  if (msIntIsWord(obj)) {
    int64_t value = msIntWordValue(obj);
    uint64_t magnitude = value < 0 ? (uint64_t)(-(value + 1)) + 1 : (uint64_t)value;
    if (value < 0) {
      MsResult result = msStrBufPut(out, "-", 1);
      if (result != MS_OK) {
        return result;
      }
    }
    return msBigintFormatWord(magnitude, base, out);
  }
  const struct MsBigInt* big = (const struct MsBigInt*)obj;
  if (big->len > SIZE_MAX / sizeof(uint32_t)) {
    return MS_ERROR_OOM;
  }
  uint32_t* magnitude = (uint32_t*)msAlloc(big->len * sizeof(uint32_t));
  if (magnitude == NULL) {
    return MS_ERROR_OOM;
  }
  memcpy(magnitude, big->limbs, big->len * sizeof(uint32_t));
  size_t len = big->len;
  if (big->sign < 0) {
    MsResult result = msStrBufPut(out, "-", 1);
    if (result != MS_OK) {
      msFree(magnitude);
      return result;
    }
  }
  size_t digitsStart = out->len;
  static const char alphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  uint32_t chunkBase = 0;
  unsigned int chunkDigits = 0;
  msBigintChunkInfo(base, &chunkBase, &chunkDigits);
  MsResult status = MS_OK;
  while (len > 0) {
    uint32_t remainder = 0;
    msBigintMagDivModSmall(magnitude, len, chunkBase, magnitude, &remainder);
    len = msBigintTrimmedLen(magnitude, len);
    unsigned int count = chunkDigits;
    for (unsigned int i = 0; i < count; ++i) {
      char digit = alphabet[remainder % (uint32_t)base];
      remainder /= (uint32_t)base;
      status = msStrBufPut(out, &digit, 1);
      if (status != MS_OK) {
        msFree(magnitude);
        return status;
      }
      if (len == 0 && remainder == 0) {
        break;
      }
    }
  }
  for (size_t i = 0; i < (out->len - digitsStart) / 2; ++i) {
    char temporary = out->data[digitsStart + i];
    out->data[digitsStart + i] = out->data[out->len - i - 1];
    out->data[out->len - i - 1] = temporary;
  }
  msFree(magnitude);
  return status;
}
