#include "object/ms_slice.h"

#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_bigint.h"
#include "object/ms_iterator.h"
#include "object/ms_str_op.h"
#include "vm/ms_state_internal.h"

static bool msSliceComponent(MsState* L, struct MsObject* value, int64_t* out) {
  if (msObjectTag(value) != MS_TYPE_INT) {
    msRaiseTypeError(L, "slice indices must be integers or nil");
    return false;
  }
  if (!msIntToInt64Checked(value, out)) {
    msRaiseRuntimeError(L, "OverflowError: slice index does not fit int64");
    return false;
  }
  return true;
}

static int64_t msSliceClampPositive(int64_t value, int64_t len) {
  if (value < 0) {
    value += len;
  }
  if (value < 0) {
    return 0;
  }
  return value > len ? len : value;
}

static int64_t msSliceClampNegative(int64_t value, int64_t len) {
  if (value < 0) {
    value += len;
  }
  if (value < -1) {
    return -1;
  }
  return value >= len ? len - 1 : value;
}

static uint64_t msSliceStepMagnitude(int64_t step) {
  MS_ASSERT(step != 0);
  return step > 0 ? (uint64_t)step : (uint64_t)(-(step + 1)) + 1;
}

static int64_t msSliceLength(int64_t distance, int64_t step) {
  MS_ASSERT(distance > 0 && step != 0);
  uint64_t magnitude = msSliceStepMagnitude(step);
  return (int64_t)(((uint64_t)distance - 1) / magnitude + 1);
}

static bool msSlicePosition(const struct MsSliceRange* range, int64_t index, uint64_t* out) {
  bool inRange = range->step > 0 ? index >= range->start : index <= range->start;
  if (!inRange) {
    return false;
  }
  uint64_t distance = range->step > 0 ? (uint64_t)(index - range->start)
      : (uint64_t)(range->start - index);
  uint64_t magnitude = msSliceStepMagnitude(range->step);
  if (distance % magnitude != 0) {
    return false;
  }
  uint64_t position = distance / magnitude;
  if (position >= (uint64_t)range->length) {
    return false;
  }
  *out = position;
  return true;
}

bool msSliceUnpack(MsState* L, int64_t len, struct MsObject* start, struct MsObject* stop,
    struct MsObject* step, struct MsSliceRange* out) {
  MS_ASSERT(L != NULL && len >= 0 && start != NULL && stop != NULL && step != NULL && out != NULL);
  int64_t stepValue = 1;
  if (msObjectTag(step) != MS_TYPE_NIL && !msSliceComponent(L, step, &stepValue)) {
    return false;
  }
  if (stepValue == 0) {
    msRaiseValueError(L, "slice step cannot be zero");
    return false;
  }
  int64_t startValue = stepValue > 0 ? 0 : len - 1;
  int64_t stopValue = stepValue > 0 ? len : -1;
  if (msObjectTag(start) != MS_TYPE_NIL && !msSliceComponent(L, start, &startValue)) {
    return false;
  }
  if (msObjectTag(stop) != MS_TYPE_NIL && !msSliceComponent(L, stop, &stopValue)) {
    return false;
  }
  if (stepValue > 0) {
    startValue = msSliceClampPositive(startValue, len);
    stopValue = msSliceClampPositive(stopValue, len);
  } else {
    startValue = msSliceClampNegative(startValue, len);
    if (msObjectTag(stop) != MS_TYPE_NIL) {
      stopValue = msSliceClampNegative(stopValue, len);
    }
  }
  out->start = startValue;
  out->stop = stopValue;
  out->step = stepValue;
  int64_t distance = stepValue > 0 ? stopValue - startValue : startValue - stopValue;
  out->length = distance > 0 ? msSliceLength(distance, stepValue) : 0;
  MS_ASSERT(out->length >= 0 && out->length <= len);
  return true;
}

struct MsObject* msListSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range) {
  MS_ASSERT(L != NULL && list != NULL && range != NULL && range->length >= 0);
  struct MsList* result = (struct MsList*)msNewList(L, range->length);
  if (result == NULL) {
    return NULL;
  }
  if (range->step == 1 && range->length > 0) {
    memcpy(result->items, list->items + range->start, (size_t)range->length * sizeof(*result->items));
  } else {
    int64_t index = range->start;
    for (int64_t i = 0; i < range->length; ++i) {
      result->items[i] = list->items[index];
      index += range->step;
    }
  }
  result->len = range->length;
  return (struct MsObject*)result;
}

static void msSliceRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static MsResult msSliceCollect(MsState* L, struct MsObject* src, struct MsList** out) {
  MS_ASSERT(L != NULL && src != NULL && out != NULL);
  *out = NULL;
  struct MsObject* items = msNewList(L, 0);
  MsResult result = items == NULL ? MS_ERROR_OOM : msVmRootPush(L, items);
  struct MsObject* iterator = NULL;
  if (result == MS_OK) {
    result = msIterGetIter(L, src, &iterator);
  }
  if (result == MS_OK) {
    result = msVmRootPush(L, iterator);
  }
  while (result == MS_OK) {
    struct MsObject* value = NULL;
    bool hasValue = false;
    result = msIterNext(L, iterator, &value, &hasValue);
    if (result != MS_OK || !hasValue) {
      break;
    }
    result = msVmRootPush(L, value);
    if (result == MS_OK) {
      result = msListAppendValue(L, (struct MsList*)items, value);
      msVmRootPop(L);
    }
  }
  if (result == MS_OK) {
    *out = (struct MsList*)items;
  }
  return result;
}

MsResult msListSetSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range,
    struct MsObject* src) {
  MS_ASSERT(L != NULL && list != NULL && range != NULL && range->length >= 0 && src != NULL);
  size_t rootDepth = L->gc.rootCount;
  struct MsList* items = NULL;
  MsResult result = msSliceCollect(L, src, &items);
  if (result != MS_OK) {
    msSliceRestoreRoots(L, rootDepth);
    return result;
  }
  if (range->step != 1) {
    if (items->len != range->length) {
      msRaiseValueError(L, "attempt to assign sequence of size %lld to extended slice of size %lld",
          (long long)items->len, (long long)range->length);
      result = msStateErrorResult(L);
    } else {
      int64_t index = range->start;
      for (int64_t i = 0; i < items->len; ++i) {
        list->items[index] = items->items[i];
        index += range->step;
      }
    }
    msSliceRestoreRoots(L, rootDepth);
    return result;
  }
  int64_t oldLen = range->length;
  int64_t newLen = items->len;
  int64_t retained = list->len - oldLen;
  if (newLen > INT64_MAX - retained) {
    msSliceRestoreRoots(L, rootDepth);
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  int64_t resultLen = retained + newLen;
  result = msListReserve(L, list, resultLen);
  if (result == MS_OK) {
    int64_t tail = list->len - range->start - oldLen;
    if (tail > 0) {
      memmove(list->items + range->start + newLen, list->items + range->start + oldLen,
          (size_t)tail * sizeof(*list->items));
    }
    if (newLen > 0) {
      memcpy(list->items + range->start, items->items, (size_t)newLen * sizeof(*list->items));
    }
    for (int64_t i = resultLen; i < list->len; ++i) {
      list->items[i] = NULL;
    }
    list->len = resultLen;
  }
  msSliceRestoreRoots(L, rootDepth);
  return result;
}

MsResult msListDelSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range) {
  MS_ASSERT(L != NULL && list != NULL && range != NULL && range->length >= 0);
  MS_UNUSED(L);
  int64_t oldLen = list->len;
  if (range->step == 1) {
    int64_t tail = oldLen - range->start - range->length;
    if (tail > 0) {
      memmove(list->items + range->start, list->items + range->start + range->length,
          (size_t)tail * sizeof(*list->items));
    }
    list->len = oldLen - range->length;
  } else {
    int64_t write = 0;
    for (int64_t read = 0; read < oldLen; ++read) {
      uint64_t position = 0;
      if (!msSlicePosition(range, read, &position)) {
        list->items[write++] = list->items[read];
      }
    }
    MS_ASSERT(write == oldLen - range->length);
    list->len = write;
  }
  for (int64_t i = list->len; i < oldLen; ++i) {
    list->items[i] = NULL;
  }
  return MS_OK;
}

struct MsObject* msStrSlice(MsState* L, struct MsString* string, const struct MsSliceRange* range) {
  MS_ASSERT(L != NULL && string != NULL && range != NULL && range->length >= 0);
  const char* data = msStringData(string);
  size_t byteLen = msStringByteLen(string);
  size_t runeCount = msUtf8RuneCount(data, byteLen);
  if (range->start == 0 && (uint64_t)range->length == (uint64_t)runeCount) {
    return (struct MsObject*)string;
  }
  if (range->length == 0) {
    return (struct MsObject*)msStringNew(&L->heap, "", 0);
  }
  if (range->step == 1) {
    size_t start = msUtf8RuneToByteIndex(data, byteLen, (size_t)range->start);
    size_t stop = msUtf8RuneToByteIndex(data, byteLen, (size_t)(range->start + range->length));
    return (struct MsObject*)msStringNew(&L->heap, data + start, stop - start);
  }
  if ((uint64_t)range->length > SIZE_MAX / sizeof(struct MsStrSlice)) {
    msStateSetOom(L);
    return NULL;
  }
  struct MsStrSlice* parts = (struct MsStrSlice*)msAlloc((size_t)range->length * sizeof(*parts));
  if (parts == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  size_t offset = 0;
  size_t resultLen = 0;
  int64_t runeIndex = 0;
  int64_t found = 0;
  while (offset < byteLen && found < range->length
      && (range->step > 0 || runeIndex <= range->start)) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(data + offset, byteLen - offset, &rune);
    if (consumed <= 0) {
      msFree(parts);
      msRaiseRuntimeError(L, "invalid UTF-8 in string slice");
      return NULL;
    }
    uint64_t outputIndex = 0;
    if (msSlicePosition(range, runeIndex, &outputIndex)) {
      parts[outputIndex].data = data + offset;
      parts[outputIndex].len = (size_t)consumed;
      ++found;
      if (!msStateAddSize(resultLen, (size_t)consumed, &resultLen)) {
        msFree(parts);
        msStateSetOom(L);
        return NULL;
      }
    }
    offset += (size_t)consumed;
    ++runeIndex;
  }
  if (found != range->length) {
    msFree(parts);
    msRaiseRuntimeError(L, "invalid UTF-8 in string slice");
    return NULL;
  }
  char* resultData = (char*)msAlloc(resultLen);
  if (resultData == NULL) {
    msFree(parts);
    msStateSetOom(L);
    return NULL;
  }
  size_t written = 0;
  for (int64_t i = 0; i < range->length; ++i) {
    memcpy(resultData + written, parts[i].data, parts[i].len);
    written += parts[i].len;
  }
  msFree(parts);
  struct MsString* result = msStringNew(&L->heap, resultData, resultLen);
  msFree(resultData);
  if (result == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  return (struct MsObject*)result;
}
