#ifndef MSLANG_SRC_OBJECT_MS_ITERATOR_H_
#define MSLANG_SRC_OBJECT_MS_ITERATOR_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_object.h"

typedef enum {
  MS_ITER_LIST,
  MS_ITER_DICT,
  MS_ITER_STR,
  MS_ITER_RANGE,
  MS_ITER_ENUMERATE,
  MS_ITER_ZIP,
  MS_ITER_MAP,
  MS_ITER_FILTER,
  MS_ITER_REVERSED
} MsIterKind;

struct MsIterator {
  struct MsObjectHeader header;
  MsIterKind kind;
  struct MsObject* source;
  struct MsObject* aux;
  int64_t cursor;
  int64_t current;
  int64_t stop;
  int64_t step;
};

struct MsRange {
  struct MsObjectHeader header;
  int64_t start;
  int64_t stop;
  int64_t step;
};

struct MsObject* msIterNew(MsState* L, MsIterKind kind, struct MsObject* source);
struct MsObject* msRangeNew(MsState* L, int64_t start, int64_t stop, int64_t step);
int64_t msRangeLen(const struct MsRange* range);
struct MsObject* msRangeGet(MsState* L, const struct MsRange* range, int64_t index);
MsResult msIterGetIter(MsState* L, struct MsObject* obj, struct MsObject** out);
MsResult msIterNext(MsState* L, struct MsObject* iter, struct MsObject** out, bool* hasValue);
struct MsObject* msIterMethod(MsState* L, struct MsString* name, bool create);

#endif  // MSLANG_SRC_OBJECT_MS_ITERATOR_H_
