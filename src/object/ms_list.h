#ifndef MSLANG_SRC_OBJECT_MS_LIST_H_
#define MSLANG_SRC_OBJECT_MS_LIST_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_object.h"

struct MsList {
  struct MsObjectHeader header;
  struct MsObject** items;
  int64_t len;
  int64_t capacity;
};

struct MsObject* msNewList(MsState* L, int64_t capacity);
MsResult msListReserve(MsState* L, struct MsList* list, int64_t capacity);
bool msListNormalizeIndex(int64_t len, int64_t index, int64_t* out);
struct MsObject* msListGetValue(MsState* L, struct MsList* list, int64_t index);
MsResult msListSetValue(MsState* L, struct MsList* list, int64_t index, struct MsObject* value);
MsResult msListAppendValue(MsState* L, struct MsList* list, struct MsObject* value);
MsResult msListInsert(MsState* L, struct MsList* list, int64_t index, struct MsObject* value);
struct MsObject* msListPop(MsState* L, struct MsList* list);
bool msListRemove(MsState* L, struct MsList* list, struct MsObject* value);
bool msListContains(MsState* L, struct MsList* list, struct MsObject* value);
bool msListEqual(MsState* L, struct MsList* a, struct MsList* b);
struct MsObject* msListMethod(MsState* L, struct MsString* name, bool create);
MsResult msListDelete(MsState* L, struct MsList* list, int64_t index);
void msListReleaseStorage(struct MsList* list);

static inline int64_t msListLen(const struct MsList* list) {
  return list->len;
}

#endif  // MSLANG_SRC_OBJECT_MS_LIST_H_
