#include "object/ms_iterator.h"

#include <string.h>

#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_list.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static void msIterRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static uint64_t msRangeCount(const struct MsRange* range) {
  uint64_t count = 0;
  if (range->step > 0 && range->start < range->stop) {
    uint64_t delta = (uint64_t)range->stop - (uint64_t)range->start;
    count = 1 + (delta - 1) / (uint64_t)range->step;
  } else if (range->step < 0 && range->start > range->stop) {
    uint64_t delta = (uint64_t)range->start - (uint64_t)range->stop;
    uint64_t distance = (uint64_t)(-(range->step + 1)) + 1;
    count = 1 + (delta - 1) / distance;
  }
  return count;
}

static int64_t msRangeValueAt(const struct MsRange* range, int64_t index) {
  uint64_t bits = (uint64_t)range->start + (uint64_t)index * (uint64_t)range->step;
  int64_t value = 0;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

struct MsObject* msRangeNew(MsState* L, int64_t start, int64_t stop, int64_t step) {
  MS_ASSERT(L != NULL);
  if (step == 0) {
    msRaiseValueError(L, "range() step must not be zero");
    return NULL;
  }
  struct MsRange range = {
    .start = start,
    .stop = stop,
    .step = step,
  };
  if (msRangeCount(&range) > (uint64_t)INT64_MAX) {
    msRaiseValueError(L, "range() result has too many items");
    return NULL;
  }
  struct MsRange* result = (struct MsRange*)msObjectAlloc(&L->heap, MS_TYPE_RANGE, sizeof(*result));
  if (result == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  result->start = start;
  result->stop = stop;
  result->step = step;
  return (struct MsObject*)result;
}

int64_t msRangeLen(const struct MsRange* range) {
  MS_ASSERT(range != NULL && range->step != 0);
  return (int64_t)msRangeCount(range);
}

struct MsObject* msRangeGet(MsState* L, const struct MsRange* range, int64_t index) {
  MS_ASSERT(L != NULL && range != NULL);
  int64_t normalized = 0;
  if (!msListNormalizeIndex(msRangeLen(range), index, &normalized)) {
    msRaiseRuntimeError(L, "IndexError: range index out of range");
    return NULL;
  }
  struct MsInt* value = msIntNew(&L->heap, msRangeValueAt(range, normalized));
  if (value == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  return (struct MsObject*)value;
}

struct MsObject* msIterNew(MsState* L, MsIterKind kind, struct MsObject* source) {
  MS_ASSERT(L != NULL);
  size_t rootDepth = L->gc.rootCount;
  if (source != NULL && msVmRootPush(L, source) != MS_OK) {
    return NULL;
  }
  struct MsIterator* iterator = (struct MsIterator*)msObjectAlloc(&L->heap, MS_TYPE_ITERATOR,
      sizeof(*iterator));
  if (iterator == NULL) {
    msStateSetOom(L);
    msIterRestoreRoots(L, rootDepth);
    return NULL;
  }
  iterator->kind = kind;
  iterator->source = kind == MS_ITER_RANGE ? NULL : source;
  iterator->aux = msHeapNil(&L->heap);
  iterator->cursor = 0;
  iterator->current = 0;
  iterator->stop = 0;
  iterator->step = 1;
  if (kind == MS_ITER_RANGE && source != NULL) {
    const struct MsRange* range = (const struct MsRange*)source;
    iterator->current = range->start;
    iterator->stop = range->stop;
    iterator->step = range->step;
  }
  msIterRestoreRoots(L, rootDepth);
  return (struct MsObject*)iterator;
}

static MsResult msIterMakePair(MsState* L, struct MsObject* first, struct MsObject* second,
    struct MsObject** out) {
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, first);
  if (result == MS_OK) {
    result = msVmRootPush(L, second);
  }
  struct MsObject* pair = result == MS_OK ? msNewList(L, 2) : NULL;
  if (result == MS_OK && pair == NULL) {
    msStateSetOom(L);
    result = MS_ERROR_OOM;
  }
  if (pair != NULL) {
    result = msVmRootPush(L, pair);
  }
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)pair, first);
  }
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)pair, second);
  }
  if (result == MS_OK) {
    *out = pair;
  }
  msIterRestoreRoots(L, rootDepth);
  return result;
}

static MsResult msIterNextList(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  MS_UNUSED(L);
  struct MsList* list = (struct MsList*)iterator->source;
  if (iterator->cursor >= list->len) {
    return MS_OK;
  }
  *out = list->items[iterator->cursor++];
  *hasValue = true;
  return MS_OK;
}

static MsResult msIterNextDict(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  if (!msDictNext((const struct MsDict*)iterator->source, &iterator->cursor, &key, &value)) {
    return MS_OK;
  }
  MsResult result = msIterMakePair(L, key, value, out);
  *hasValue = result == MS_OK;
  return result;
}

static MsResult msIterNextString(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  const struct MsString* string = (const struct MsString*)iterator->source;
  size_t offset = (size_t)iterator->cursor;
  if (offset >= msStringByteLen(string)) {
    return MS_OK;
  }
  uint32_t rune = 0;
  int consumed = msUtf8DecodeRune(msStringData(string) + offset, msStringByteLen(string) - offset, &rune);
  if (consumed <= 0) {
    msRaiseRuntimeError(L, "invalid UTF-8 in string iterator");
    return msStateErrorResult(L);
  }
  struct MsString* character = msStringNew(&L->heap, msStringData(string) + offset, (size_t)consumed);
  if (character == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  iterator->cursor += consumed;
  *out = (struct MsObject*)character;
  *hasValue = true;
  return MS_OK;
}

static MsResult msIterNextRange(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  bool exhausted = iterator->step > 0 ? iterator->current >= iterator->stop
      : iterator->current <= iterator->stop;
  if (exhausted) {
    return MS_OK;
  }
  struct MsObject* value = (struct MsObject*)msIntNew(&L->heap, iterator->current);
  if (value == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  if (iterator->step > 0) {
    uint64_t distance = (uint64_t)iterator->stop - (uint64_t)iterator->current;
    iterator->current = distance <= (uint64_t)iterator->step
        ? iterator->stop : iterator->current + iterator->step;
  } else {
    uint64_t distance = (uint64_t)iterator->current - (uint64_t)iterator->stop;
    uint64_t step = (uint64_t)(-(iterator->step + 1)) + 1;
    if (distance <= step) {
      iterator->current = iterator->stop;
    } else {
      uint64_t bits = (uint64_t)iterator->current + (uint64_t)iterator->step;
      memcpy(&iterator->current, &bits, sizeof(iterator->current));
    }
  }
  *out = value;
  *hasValue = true;
  return MS_OK;
}

static MsResult msIterNextEnumerate(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  struct MsObject* value = NULL;
  bool innerHasValue = false;
  MsResult result = msIterNext(L, iterator->source, &value, &innerHasValue);
  if (result != MS_OK || !innerHasValue) {
    return result;
  }
  size_t rootDepth = L->gc.rootCount;
  result = msVmRootPush(L, value);
  struct MsObject* index = result == MS_OK ? (struct MsObject*)msIntNew(&L->heap, iterator->cursor) : NULL;
  if (result == MS_OK && index == NULL) {
    msStateSetOom(L);
    result = MS_ERROR_OOM;
  }
  if (result == MS_OK) {
    result = msIterMakePair(L, index, value, out);
  }
  msIterRestoreRoots(L, rootDepth);
  if (result == MS_OK) {
    ++iterator->cursor;
    *hasValue = true;
  }
  return result;
}

static MsResult msIterNextZip(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  struct MsList* iterators = (struct MsList*)iterator->source;
  if (iterators->len == 0) {
    return MS_OK;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* row = msNewList(L, iterators->len);
  if (row == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  MsResult result = msVmRootPush(L, row);
  for (int64_t i = 0; result == MS_OK && i < iterators->len; ++i) {
    struct MsObject* value = NULL;
    bool innerHasValue = false;
    result = msIterNext(L, iterators->items[i], &value, &innerHasValue);
    if (result == MS_OK && !innerHasValue) {
      msIterRestoreRoots(L, rootDepth);
      return MS_OK;
    }
    if (result == MS_OK) {
      result = msVmRootPush(L, value);
    }
    if (result == MS_OK) {
      result = msListAppendValue(L, (struct MsList*)row, value);
    }
  }
  if (result == MS_OK) {
    *out = row;
    *hasValue = true;
  }
  msIterRestoreRoots(L, rootDepth);
  return result;
}

static MsResult msIterCallUnary(MsState* L, struct MsObject* callable, struct MsObject* value,
    struct MsObject** out) {
  struct MsObject* positional[1] = {value};
  struct MsCallArgs args = {.pos = positional, .posLen = 1};
  return msVmCallObject(L, &L->main, callable, &args, out);
}

static MsResult msIterNextMap(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  struct MsObject* value = NULL;
  bool innerHasValue = false;
  MsResult result = msIterNext(L, iterator->source, &value, &innerHasValue);
  if (result != MS_OK || !innerHasValue) {
    return result;
  }
  size_t rootDepth = L->gc.rootCount;
  result = msVmRootPush(L, value);
  if (result == MS_OK) {
    result = msIterCallUnary(L, iterator->aux, value, out);
  }
  *hasValue = result == MS_OK;
  msIterRestoreRoots(L, rootDepth);
  return result;
}

static MsResult msIterNextFilter(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  for (;;) {
    struct MsObject* value = NULL;
    bool innerHasValue = false;
    MsResult result = msIterNext(L, iterator->source, &value, &innerHasValue);
    if (result != MS_OK || !innerHasValue) {
      return result;
    }
    size_t rootDepth = L->gc.rootCount;
    result = msVmRootPush(L, value);
    bool keep = false;
    if (result == MS_OK && msObjectTag(iterator->aux) == MS_TYPE_NIL) {
      result = msObjectTruthy(L, value, &keep);
    } else if (result == MS_OK) {
      struct MsObject* decision = NULL;
      result = msIterCallUnary(L, iterator->aux, value, &decision);
      if (result == MS_OK) {
        result = msVmRootPush(L, decision);
      }
      if (result == MS_OK) {
        result = msObjectTruthy(L, decision, &keep);
      }
    }
    msIterRestoreRoots(L, rootDepth);
    if (result != MS_OK) {
      return result;
    }
    if (keep) {
      *out = value;
      *hasValue = true;
      return MS_OK;
    }
  }
}

static MsResult msIterNextReversed(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  if (iterator->cursor < 0) {
    return MS_OK;
  }
  if (msObjectTag(iterator->source) == MS_TYPE_LIST) {
    struct MsList* list = (struct MsList*)iterator->source;
    if (iterator->cursor >= list->len) {
      iterator->cursor = list->len - 1;
    }
    if (iterator->cursor < 0) {
      return MS_OK;
    }
    *out = list->items[iterator->cursor--];
  } else if (msObjectTag(iterator->source) == MS_TYPE_RANGE) {
    const struct MsRange* range = (const struct MsRange*)iterator->source;
    if (iterator->cursor >= msRangeLen(range)) {
      return MS_OK;
    }
    *out = (struct MsObject*)msIntNew(&L->heap, msRangeValueAt(range, iterator->cursor--));
    if (*out == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
  } else {
    const struct MsString* string = (const struct MsString*)iterator->source;
    size_t end = (size_t)iterator->cursor;
    if (end == 0) {
      iterator->cursor = -1;
      return MS_OK;
    }
    size_t offset = 0;
    size_t previous = 0;
    while (offset < end) {
      uint32_t rune = 0;
      previous = offset;
      int consumed = msUtf8DecodeRune(msStringData(string) + offset, end - offset, &rune);
      if (consumed <= 0) {
        msRaiseRuntimeError(L, "invalid UTF-8 in reversed iterator");
        return msStateErrorResult(L);
      }
      offset += (size_t)consumed;
    }
    struct MsString* character = msStringNew(&L->heap, msStringData(string) + previous, end - previous);
    if (character == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    iterator->cursor = previous == 0 ? -1 : (int64_t)previous;
    *out = (struct MsObject*)character;
  }
  *hasValue = true;
  return MS_OK;
}

static MsResult msIterNextNative(MsState* L, struct MsIterator* iterator, struct MsObject** out,
    bool* hasValue) {
  switch (iterator->kind) {
    case MS_ITER_LIST:
      return msIterNextList(L, iterator, out, hasValue);
    case MS_ITER_DICT:
      return msIterNextDict(L, iterator, out, hasValue);
    case MS_ITER_STR:
      return msIterNextString(L, iterator, out, hasValue);
    case MS_ITER_RANGE:
      return msIterNextRange(L, iterator, out, hasValue);
    case MS_ITER_ENUMERATE:
      return msIterNextEnumerate(L, iterator, out, hasValue);
    case MS_ITER_ZIP:
      return msIterNextZip(L, iterator, out, hasValue);
    case MS_ITER_MAP:
      return msIterNextMap(L, iterator, out, hasValue);
    case MS_ITER_FILTER:
      return msIterNextFilter(L, iterator, out, hasValue);
    case MS_ITER_REVERSED:
      return msIterNextReversed(L, iterator, out, hasValue);
    default:
      msRaiseRuntimeError(L, "invalid native iterator kind");
      return msStateErrorResult(L);
  }
}

MsResult msIterGetIter(MsState* L, struct MsObject* obj, struct MsObject** out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL);
  *out = NULL;
  if (msObjectTag(obj) == MS_TYPE_ITERATOR) {
    *out = obj;
    return MS_OK;
  }
  MsIterKind kind;
  switch (msObjectTag(obj)) {
    case MS_TYPE_LIST: kind = MS_ITER_LIST; break;
    case MS_TYPE_DICT: kind = MS_ITER_DICT; break;
    case MS_TYPE_STRING: kind = MS_ITER_STR; break;
    case MS_TYPE_RANGE: kind = MS_ITER_RANGE; break;
    case MS_TYPE_INSTANCE: {
      size_t rootDepth = L->gc.rootCount;
      MsResult result = msVmRootPush(L, obj);
      struct MsObject* iterator = NULL;
      if (result == MS_OK && msMagicFind(L, obj, MS_MAGIC_ITER) == NULL) {
        const struct MsString* name = msHeapType(&L->heap, msObjectTag(obj))->name;
        msRaiseTypeError(L, "object is not iterable: '%s'", msStringData(name));
        result = msStateErrorResult(L);
      } else if (result == MS_OK) {
        result = msMagicCall(L, obj, MS_MAGIC_ITER, 0, NULL, &iterator);
      }
      if (result == MS_OK && iterator == NULL) {
        msRaiseTypeError(L, "__iter__ returned non-iterator");
        result = msStateErrorResult(L);
      }
      if (result == MS_OK) {
        result = msVmRootPush(L, iterator);
      }
      if (result == MS_OK && msObjectTag(iterator) != MS_TYPE_ITERATOR
          && (msObjectTag(iterator) != MS_TYPE_INSTANCE
              || msMagicFind(L, iterator, MS_MAGIC_NEXT) == NULL)) {
        msRaiseTypeError(L, "__iter__ returned non-iterator");
        result = msStateErrorResult(L);
      }
      if (result == MS_OK) {
        *out = iterator;
      }
      msIterRestoreRoots(L, rootDepth);
      return result;
    }
    default: {
      const struct MsString* name = msHeapType(&L->heap, msObjectTag(obj))->name;
      msRaiseTypeError(L, "object is not iterable: '%s'", msStringData(name));
      return msStateErrorResult(L);
    }
  }
  struct MsObject* iterator = msIterNew(L, kind, obj);
  if (iterator == NULL) {
    return msStateErrorResult(L);
  }
  *out = iterator;
  return MS_OK;
}

MsResult msIterNext(MsState* L, struct MsObject* iter, struct MsObject** out, bool* hasValue) {
  MS_ASSERT(L != NULL && iter != NULL && out != NULL && hasValue != NULL);
  *out = NULL;
  *hasValue = false;
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, iter);
  if (result == MS_OK && msObjectTag(iter) == MS_TYPE_ITERATOR) {
    result = msIterNextNative(L, (struct MsIterator*)iter, out, hasValue);
  } else if (result == MS_OK && msObjectTag(iter) == MS_TYPE_INSTANCE
      && msMagicFind(L, iter, MS_MAGIC_NEXT) != NULL) {
    result = msMagicCall(L, iter, MS_MAGIC_NEXT, 0, NULL, out);
    if (result != MS_OK && msExceptionIsA(L, L->error, msExceptionTypeOf(L, MS_EXC_STOP_ITERATION))) {
      msStateClearError(L);
      result = MS_OK;
      *out = NULL;
    } else if (result == MS_OK) {
      *hasValue = true;
    }
  } else if (result == MS_OK) {
    const struct MsString* name = msHeapType(&L->heap, msObjectTag(iter))->name;
    msRaiseTypeError(L, "object is not an iterator: '%s'", msStringData(name));
    result = msStateErrorResult(L);
  }
  msIterRestoreRoots(L, rootDepth);
  return result;
}

static struct MsObject* msIterNextMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 1) {
    msRaiseTypeError(L, "__next__() takes no arguments");
    return NULL;
  }
  if (argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_ITERATOR) {
    msRaiseTypeError(L, "__next__() requires an iterator receiver");
    return NULL;
  }
  struct MsObject* value = NULL;
  bool hasValue = false;
  if (msIterNext(L, argv[0], &value, &hasValue) != MS_OK) {
    return NULL;
  }
  if (!hasValue) {
    msRaiseRuntimeError(L, "StopIteration: iterator exhausted");
    return NULL;
  }
  return value;
}

struct MsObject* msIterMethod(MsState* L, struct MsString* name, bool create) {
  MS_ASSERT(L != NULL && name != NULL);
  static const char methodName[] = "__next__";
  if (msStringByteLen(name) != sizeof(methodName) - 1
      || memcmp(msStringData(name), methodName, sizeof(methodName) - 1) != 0) {
    return NULL;
  }
  if (!create) {
    return (struct MsObject*)name;
  }
  if (L->iteratorMethods[0] != NULL) {
    return L->iteratorMethods[0];
  }
  struct MsString* internedName = msStringFromCStr(&L->heap, methodName);
  if (internedName == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  struct MsObject* method = msNewCFunction(L, internedName, msIterNextMethod);
  if (method != NULL) {
    L->iteratorMethods[0] = method;
  }
  return method;
}
