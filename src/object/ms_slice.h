#ifndef MSLANG_SRC_OBJECT_MS_SLICE_H_
#define MSLANG_SRC_OBJECT_MS_SLICE_H_

#include <stdbool.h>
#include <stdint.h>

#include "object/ms_list.h"
#include "object/ms_string.h"

struct MsSliceRange {
  int64_t start;
  int64_t stop;
  int64_t step;
  int64_t length;
};

bool msSliceUnpack(MsState* L, int64_t len, struct MsObject* start, struct MsObject* stop,
    struct MsObject* step, struct MsSliceRange* out);
struct MsObject* msListSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range);
MsResult msListSetSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range,
    struct MsObject* src);
MsResult msListDelSlice(MsState* L, struct MsList* list, const struct MsSliceRange* range);
struct MsObject* msStrSlice(MsState* L, struct MsString* string, const struct MsSliceRange* range);

#endif  // MSLANG_SRC_OBJECT_MS_SLICE_H_
