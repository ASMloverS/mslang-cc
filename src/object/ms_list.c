#include "object/ms_list.h"

#include <string.h>

#include <mslang/container.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

struct MsObject* msNewList(MsState* L, int64_t capacity) {
  if (capacity < 0) {
    msRaiseValueError(L, "list capacity must be non-negative");
    return NULL;
  }
  if ((uint64_t)capacity > SIZE_MAX / sizeof(struct MsObject*)) {
    msStateSetOom(L);
    return NULL;
  }
  struct MsList* list = (struct MsList*)msObjectAlloc(&L->heap, MS_TYPE_LIST, sizeof(struct MsList));
  if (list == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  list->items = NULL;
  list->len = 0;
  list->capacity = 0;
  if (capacity > 0) {
    list->items = (struct MsObject**)msAlloc((size_t)capacity * sizeof(*list->items));
    if (list->items == NULL) {
      msObjectFree(&L->heap, (struct MsObject*)list);
      msStateSetOom(L);
      return NULL;
    }
    list->capacity = capacity;
  }
  return (struct MsObject*)list;
}

MsResult msListAppendValue(MsState* L, struct MsList* list, struct MsObject* value) {
  MS_ASSERT(list != NULL);
  MS_ASSERT(value != NULL);
  if (list->len == list->capacity) {
    if (list->capacity > INT64_MAX / 2) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    int64_t newCapacity = list->capacity == 0 ? 4 : list->capacity * 2;
    if ((uint64_t)newCapacity > SIZE_MAX / sizeof(*list->items)) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    struct MsObject** items = (struct MsObject**)msRealloc(list->items,
        (size_t)newCapacity * sizeof(*items));
    if (items == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    list->items = items;
    list->capacity = newCapacity;
  }
  list->items[list->len++] = value;
  return MS_OK;
}

bool msListNormalizeIndex(int64_t len, int64_t index, int64_t* out) {
  MS_ASSERT(len >= 0);
  MS_ASSERT(out != NULL);
  if (index < 0) {
    if (index < -len) {
      return false;
    }
    index += len;
  }
  if (index < 0 || index >= len) {
    return false;
  }
  *out = index;
  return true;
}

struct MsObject* msListGetValue(MsState* L, struct MsList* list, int64_t index) {
  MS_ASSERT(list != NULL);
  int64_t normalized = 0;
  if (!msListNormalizeIndex(list->len, index, &normalized)) {
    msRaiseRuntimeError(L, "list index out of range");
    return NULL;
  }
  return list->items[normalized];
}

MsResult msListSetValue(MsState* L, struct MsList* list, int64_t index, struct MsObject* value) {
  MS_ASSERT(list != NULL);
  MS_ASSERT(value != NULL);
  int64_t normalized = 0;
  if (!msListNormalizeIndex(list->len, index, &normalized)) {
    msRaiseRuntimeError(L, "list index out of range");
    return MS_ERROR_RUNTIME;
  }
  list->items[normalized] = value;
  return MS_OK;
}

MsResult msListDelete(MsState* L, struct MsList* list, int64_t index) {
  MS_ASSERT(list != NULL);
  int64_t normalized = 0;
  if (!msListNormalizeIndex(list->len, index, &normalized)) {
    msRaiseRuntimeError(L, "list index out of range");
    return MS_ERROR_RUNTIME;
  }
  int64_t remaining = list->len - normalized - 1;
  memmove(list->items + normalized, list->items + normalized + 1, (size_t)remaining * sizeof(*list->items));
  --list->len;
  list->items[list->len] = NULL;
  return MS_OK;
}

int64_t msLen(MsState* L, MsObject* container) {
  if (L == NULL) {
    return -1;
  }
  if (container == NULL) {
    msRaiseTypeError(L, "msLen() requires a container");
    return -1;
  }
  switch (msObjectTag(container)) {
    case MS_TYPE_STRING:
      return msStringLen((struct MsString*)container);
    case MS_TYPE_LIST:
      return msListLen((struct MsList*)container);
    case MS_TYPE_DICT:
      return msDictLen((struct MsDict*)container);
    default:
      msRaiseTypeError(L, "msLen() requires a string, list, or dict");
      return -1;
  }
}

MsObject* msListGet(MsState* L, MsObject* list, int64_t index) {
  if (L == NULL) {
    return NULL;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListGet() requires a list");
    return NULL;
  }
  return msListGetValue(L, (struct MsList*)list, index);
}

void msListSet(MsState* L, MsObject* list, int64_t index, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListSet() requires a list");
    return;
  }
  if (value == NULL) {
    msRaiseTypeError(L, "msListSet() value must not be null");
    return;
  }
  (void)msListSetValue(L, (struct MsList*)list, index, value);
}

void msListAppend(MsState* L, MsObject* list, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListAppend() requires a list");
    return;
  }
  if (value == NULL) {
    msRaiseTypeError(L, "msListAppend() value must not be null");
    return;
  }
  (void)msListAppendValue(L, (struct MsList*)list, value);
}

void msListReleaseStorage(struct MsList* list) {
  MS_ASSERT(list != NULL);
  msFree(list->items);
  list->items = NULL;
  list->len = 0;
  list->capacity = 0;
}
