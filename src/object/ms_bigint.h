#ifndef MSLANG_SRC_OBJECT_MS_BIGINT_H_
#define MSLANG_SRC_OBJECT_MS_BIGINT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_object.h"
#include "object/ms_str_op.h"

#if defined(_MSC_VER) && !defined(__clang__)
// MSVC C mode does not implement C11 flexible array members and warns C4200;
// the layout and semantics used here are the standard ones.
#pragma warning(push)
#pragma warning(disable: 4200)
#endif

struct MsBigInt {
  struct MsObjectHeader header;
  MsIntRepr repr;
  int sign;
  size_t len;
  size_t cap;
  uint32_t limbs[];
};

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

static inline bool msIntIsBig(const struct MsObject* obj) {
  return !msIntIsWord(obj);
}

static inline int64_t msIntAsInt64(const struct MsObject* obj) {
  return msIntWordValue(obj);
}

int msIntCompare(const struct MsObject* a, const struct MsObject* b);
bool msIntCompareDouble(const struct MsObject* a, double b, int* cmp);
uint32_t msIntHash(const struct MsObject* obj);
double msIntToDouble(const struct MsObject* obj, bool* overflow);
MsResult msIntFromDouble(MsState* L, double v, struct MsObject** out);
bool msIntToInt64Checked(const struct MsObject* obj, int64_t* out);

struct MsObject* msIntAdd(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntSub(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntMul(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntFloorDiv(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntMod(MsState* L, struct MsObject* a, struct MsObject* b);
MsResult msIntDivMod(MsState* L, struct MsObject* a, struct MsObject* b,
    struct MsObject** outQ, struct MsObject** outR);
struct MsObject* msIntPow(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntNeg(MsState* L, struct MsObject* a);
struct MsObject* msIntAbs(MsState* L, struct MsObject* a);

struct MsObject* msIntBitAnd(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntBitOr(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntBitXor(MsState* L, struct MsObject* a, struct MsObject* b);
struct MsObject* msIntInvert(MsState* L, struct MsObject* a);
struct MsObject* msIntShl(MsState* L, struct MsObject* a, struct MsObject* count);
struct MsObject* msIntShr(MsState* L, struct MsObject* a, struct MsObject* count);

MsResult msBigintParseDigits(MsState* L, const char* digits, size_t len,
    int base, bool negative, struct MsObject** out);
struct MsObject* msNewIntFromString(MsState* L, const char* text, int64_t base);
MsResult msBigintFormat(const struct MsObject* obj, int base, struct MsStrBuf* out);

#endif  // MSLANG_SRC_OBJECT_MS_BIGINT_H_
