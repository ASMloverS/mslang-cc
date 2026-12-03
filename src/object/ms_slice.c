#include "object/ms_slice.h"

#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_str_op.h"
#include "vm/ms_state_internal.h"

static bool msSliceComponent(MsState* L, struct MsObject* value, int64_t* out) {
  if (msObjectTag(value) != MS_TYPE_INT) {
    msRaiseTypeError(L, "slice indices must be integers or nil");
    return false;
  }
  *out = msIntWordValue(value);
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

static int64_t msSliceLength(int64_t distance, int64_t step) {
  MS_ASSERT(distance > 0 && step != 0);
  uint64_t magnitude = step > 0 ? (uint64_t)step : (uint64_t)(-(step + 1)) + 1;
  return (int64_t)(((uint64_t)distance - 1) / magnitude + 1);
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
  uint64_t magnitude = range->step > 0
      ? (uint64_t)range->step : (uint64_t)(-(range->step + 1)) + 1;
  while (offset < byteLen && found < range->length
      && (range->step > 0 || runeIndex <= range->start)) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(data + offset, byteLen - offset, &rune);
    if (consumed <= 0) {
      msFree(parts);
      msRaiseRuntimeError(L, "invalid UTF-8 in string slice");
      return NULL;
    }
    uint64_t distance = range->step > 0 ? (uint64_t)(runeIndex - range->start)
        : (uint64_t)(range->start - runeIndex);
    bool inRange = range->step > 0 ? runeIndex >= range->start : runeIndex <= range->start;
    if (inRange && distance % magnitude == 0) {
      uint64_t outputIndex = distance / magnitude;
      if (outputIndex < (uint64_t)range->length) {
        parts[outputIndex].data = data + offset;
        parts[outputIndex].len = (size_t)consumed;
        ++found;
        if (!msStateAddSize(resultLen, (size_t)consumed, &resultLen)) {
          msFree(parts);
          msStateSetOom(L);
          return NULL;
        }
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
