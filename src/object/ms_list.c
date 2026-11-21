#include "object/ms_list.h"

#include <string.h>

#include <mslang/container.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

struct MsObject* msNewList(MsState* L, int64_t capacity) {
  if (L == NULL) {
    return NULL;
  }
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
    msGcAccountAlloc(&L->gc, (size_t)capacity * sizeof(*list->items));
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
    msGcAccountAlloc(&L->gc, (size_t)(newCapacity - list->capacity) * sizeof(*items));
    list->capacity = newCapacity;
  }
  list->items[list->len++] = value;
  return MS_OK;
}

MsResult msListInsert(MsState* L, struct MsList* list, int64_t index, struct MsObject* value) {
  MS_ASSERT(list != NULL);
  MS_ASSERT(value != NULL);
  if (index < 0) {
    index = index < -list->len ? 0 : index + list->len;
  } else if (index > list->len) {
    index = list->len;
  }
  MsResult result = msListAppendValue(L, list, value);
  if (result != MS_OK) {
    return result;
  }
  int64_t remaining = list->len - index - 1;
  if (remaining > 0) {
    memmove(list->items + index + 1, list->items + index, (size_t)remaining * sizeof(*list->items));
  }
  list->items[index] = value;
  return MS_OK;
}

struct MsObject* msListPop(MsState* L, struct MsList* list) {
  MS_ASSERT(list != NULL);
  if (list->len == 0) {
    msRaiseRuntimeError(L, "pop from empty list");
    return NULL;
  }
  --list->len;
  struct MsObject* value = list->items[list->len];
  list->items[list->len] = NULL;
  return value;
}

bool msListRemove(MsState* L, struct MsList* list, struct MsObject* value) {
  MS_ASSERT(list != NULL);
  MS_ASSERT(value != NULL);
  for (int64_t i = 0; i < list->len; ++i) {
    bool equal = msObjectValueEquals(L, list->items[i], value);
    if (msStateErrorResult(L) != MS_OK) {
      return false;
    }
    if (!equal) {
      continue;
    }
    int64_t remaining = list->len - i - 1;
    memmove(list->items + i, list->items + i + 1, (size_t)remaining * sizeof(*list->items));
    --list->len;
    list->items[list->len] = NULL;
    return true;
  }
  msRaiseRuntimeError(L, "list.remove(x): x not in list");
  return false;
}

bool msListContains(MsState* L, struct MsList* list, struct MsObject* value) {
  MS_ASSERT(list != NULL);
  MS_ASSERT(value != NULL);
  for (int64_t i = 0; i < list->len; ++i) {
    if (msObjectValueEquals(L, list->items[i], value)) {
      return true;
    }
    if (msStateErrorResult(L) != MS_OK) {
      return false;
    }
  }
  return false;
}

bool msListEqual(MsState* L, struct MsList* a, struct MsList* b) {
  if (a == b) {
    return true;
  }
  if (a->len != b->len) {
    return false;
  }
  for (int64_t i = 0; i < a->len; ++i) {
    if (!msObjectValueEquals(L, a->items[i], b->items[i])) {
      return false;
    }
  }
  return true;
}

static struct MsList* msListMethodSelf(MsState* L, const char* name, int64_t argc,
    struct MsObject** argv, int64_t expected) {
  if (argc != expected) {
    int64_t visible = expected - 1;
    msRaiseTypeError(L, "%s() takes exactly %lld argument%s", name, (long long)visible,
        visible == 1 ? "" : "s");
    return NULL;
  }
  if (argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "%s() requires a list receiver", name);
    return NULL;
  }
  return (struct MsList*)argv[0];
}

static struct MsObject* msListAppendMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsList* list = msListMethodSelf(L, "list.append", argc, argv, 2);
  if (list == NULL || msListAppendValue(L, list, argv[1]) != MS_OK) {
    return NULL;
  }
  return msNewNil(L);
}

static struct MsObject* msListInsertMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsList* list = msListMethodSelf(L, "list.insert", argc, argv, 3);
  if (list == NULL) {
    return NULL;
  }
  if (msObjectTag(argv[1]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "list.insert() index must be int");
    return NULL;
  }
  if (msListInsert(L, list, msIntWordValue(argv[1]), argv[2]) != MS_OK) {
    return NULL;
  }
  return msNewNil(L);
}

static struct MsObject* msListPopMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsList* list = msListMethodSelf(L, "list.pop", argc, argv, 1);
  return list == NULL ? NULL : msListPop(L, list);
}

static struct MsObject* msListRemoveMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsList* list = msListMethodSelf(L, "list.remove", argc, argv, 2);
  if (list == NULL || !msListRemove(L, list, argv[1])) {
    return NULL;
  }
  return msNewNil(L);
}

struct MsListMethodEntry {
  const char* name;
  MsCFunction func;
};

static const struct MsListMethodEntry msListMethodTable[] = {
  {"append", msListAppendMethod},
  {"insert", msListInsertMethod},
  {"pop", msListPopMethod},
  {"remove", msListRemoveMethod},
};

struct MsObject* msListMethod(MsState* L, struct MsString* name, bool create) {
  MS_ASSERT(L != NULL && name != NULL);
  for (size_t i = 0; i < MS_ARRAY_LEN(msListMethodTable); ++i) {
    const struct MsListMethodEntry* entry = &msListMethodTable[i];
    if (msStringByteLen(name) != strlen(entry->name)
        || memcmp(msStringData(name), entry->name, msStringByteLen(name)) != 0) {
      continue;
    }
    if (!create) {
      return (struct MsObject*)name;
    }
    if (L->listMethods[i] != NULL) {
      return L->listMethods[i];
    }
    struct MsString* methodName = msStringFromCStr(&L->heap, entry->name);
    if (methodName == NULL) {
      msStateSetOom(L);
      return NULL;
    }
    struct MsObject* method = msNewCFunction(L, methodName, entry->func);
    if (method == NULL) {
      return NULL;
    }
    L->listMethods[i] = method;
    return method;
  }
  return NULL;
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
      return msStringByteLen((struct MsString*)container);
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
