#include "object/ms_class.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

#define MS_NAMETABLE_TOMBSTONE ((struct MsString*)-1)

void msNameTableInit(struct MsNameTable* table) {
  MS_ASSERT(table != NULL);
  table->entries = NULL;
  table->mask = -1;
  table->used = 0;
  table->fill = 0;
}

void msNameTableDestroy(MsState* L, struct MsNameTable* table) {
  MS_UNUSED(L);
  MS_ASSERT(table != NULL);
  msFree(table->entries);
  msNameTableInit(table);
}

static int64_t msNameTableFindSlot(const struct MsNameTable* table, const struct MsString* key,
    uint32_t hash) {
  if (table->entries == NULL) {
    return -1;
  }
  int64_t slot = (int64_t)(hash & (uint32_t)table->mask);
  while (table->entries[slot].key != NULL) {
    if (table->entries[slot].key != MS_NAMETABLE_TOMBSTONE
        && table->entries[slot].hash == hash
        && msStringEquals(table->entries[slot].key, key)) {
      return slot;
    }
    slot = (slot + 1) & table->mask;
  }
  return -1;
}

struct MsObject* msNameTableGet(const struct MsNameTable* table, const struct MsString* key) {
  MS_ASSERT(table != NULL && key != NULL);
  int64_t slot = msNameTableFindSlot(table, key, key->hash);
  return slot < 0 ? NULL : table->entries[slot].value;
}

static MsResult msNameTableGrow(MsState* L, struct MsNameTable* table) {
  int64_t oldCapacity = table->mask + 1;
  if (oldCapacity > INT64_MAX / 2) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  int64_t newCapacity = oldCapacity == 0 ? 8 : oldCapacity * 2;
  if ((uint64_t)newCapacity > SIZE_MAX / sizeof(*table->entries)) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  struct MsNameEntry* entries = msAlloc((size_t)newCapacity * sizeof(*entries));
  if (entries == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  memset(entries, 0, (size_t)newCapacity * sizeof(*entries));
  int64_t newMask = newCapacity - 1;
  for (int64_t i = 0; i < oldCapacity; ++i) {
    struct MsNameEntry entry = table->entries[i];
    if (entry.key == NULL || entry.key == MS_NAMETABLE_TOMBSTONE) {
      continue;
    }
    int64_t slot = (int64_t)(entry.hash & (uint32_t)newMask);
    while (entries[slot].key != NULL) {
      slot = (slot + 1) & newMask;
    }
    entries[slot] = entry;
  }
  msFree(table->entries);
  table->entries = entries;
  table->mask = newMask;
  table->fill = table->used;
  return MS_OK;
}

MsResult msNameTableSet(MsState* L, struct MsNameTable* table, struct MsString* key,
    struct MsObject* value) {
  MS_ASSERT(L != NULL && table != NULL && key != NULL && value != NULL);
  int64_t existing = msNameTableFindSlot(table, key, key->hash);
  if (existing >= 0) {
    table->entries[existing].value = value;
    return MS_OK;
  }
  int64_t capacity = table->mask + 1;
  if (capacity == 0 || table->fill * 3 >= capacity * 2) {
    MsResult result = msNameTableGrow(L, table);
    if (result != MS_OK) {
      return result;
    }
  }
  int64_t slot = (int64_t)(key->hash & (uint32_t)table->mask);
  int64_t firstDeleted = -1;
  while (table->entries[slot].key != NULL) {
    if (table->entries[slot].key == MS_NAMETABLE_TOMBSTONE) {
      if (firstDeleted < 0) {
        firstDeleted = slot;
      }
    } else if (table->entries[slot].hash == key->hash
        && msStringEquals(table->entries[slot].key, key)) {
      table->entries[slot].value = value;
      return MS_OK;
    }
    slot = (slot + 1) & table->mask;
  }
  if (firstDeleted >= 0) {
    slot = firstDeleted;
  } else {
    ++table->fill;
  }
  table->entries[slot].key = key;
  table->entries[slot].value = value;
  table->entries[slot].hash = key->hash;
  ++table->used;
  return MS_OK;
}

bool msNameTableDelete(struct MsNameTable* table, const struct MsString* key) {
  MS_ASSERT(table != NULL && key != NULL);
  int64_t slot = msNameTableFindSlot(table, key, key->hash);
  if (slot < 0) {
    return false;
  }
  table->entries[slot].key = MS_NAMETABLE_TOMBSTONE;
  table->entries[slot].value = NULL;
  table->entries[slot].hash = 0;
  --table->used;
  return true;
}

struct MsObject* msNewClass(MsState* L, struct MsString* name) {
  MS_ASSERT(L != NULL && name != NULL);
  struct MsClass* klass = (struct MsClass*)msObjectAlloc(&L->heap, MS_TYPE_CLASS, sizeof(*klass));
  if (klass == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  klass->name = name;
  msNameTableInit(&klass->methods);
  msNameTableInit(&klass->statics);
  return (struct MsObject*)klass;
}

MsResult msClassAddMethod(MsState* L, struct MsClass* klass, struct MsString* name,
    struct MsObject* fn) {
  MS_ASSERT(klass != NULL);
  return msNameTableSet(L, &klass->methods, name, fn);
}

MsResult msClassAddStatic(MsState* L, struct MsClass* klass, struct MsString* name,
    struct MsObject* fn) {
  MS_ASSERT(klass != NULL);
  return msNameTableSet(L, &klass->statics, name, fn);
}

struct MsObject* msClassFindMethod(struct MsClass* klass, const struct MsString* name) {
  MS_ASSERT(klass != NULL);
  return msNameTableGet(&klass->methods, name);
}

struct MsObject* msClassFindStatic(struct MsClass* klass, const struct MsString* name) {
  MS_ASSERT(klass != NULL);
  return msNameTableGet(&klass->statics, name);
}

struct MsObject* msNewInstance(MsState* L, struct MsClass* klass) {
  MS_ASSERT(L != NULL && klass != NULL);
  struct MsInstance* instance = (struct MsInstance*)msObjectAlloc(&L->heap, MS_TYPE_INSTANCE,
      sizeof(*instance));
  if (instance == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  instance->klass = klass;
  msNameTableInit(&instance->attrs);
  return (struct MsObject*)instance;
}

struct MsObject* msNewBoundMethod(MsState* L, struct MsObject* receiver, struct MsObject* callable) {
  MS_ASSERT(L != NULL && receiver != NULL && callable != NULL);
  struct MsBoundMethod* method = (struct MsBoundMethod*)msObjectAlloc(&L->heap, MS_TYPE_BOUND_METHOD,
      sizeof(*method));
  if (method == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  method->receiver = receiver;
  method->callable = callable;
  return (struct MsObject*)method;
}

bool msClassIsUserDefined(MsState* L, const struct MsObject* obj) {
  if (L == NULL || obj == NULL || msObjectTag(obj) != MS_TYPE_CLASS) {
    return false;
  }
  for (int i = 0; i < MS_TYPE_COUNT; ++i) {
    if (obj == (const struct MsObject*)msHeapType(&L->heap, (MsTypeTag)i)) {
      return false;
    }
  }
  return true;
}

static struct MsObject* msClassLookupAttr(MsState* L, struct MsObject* obj, struct MsString* name,
    bool* bind) {
  if (bind != NULL) {
    *bind = false;
  }
  if (msObjectTag(obj) == MS_TYPE_INSTANCE) {
    struct MsInstance* instance = (struct MsInstance*)obj;
    struct MsObject* value = msNameTableGet(&instance->attrs, name);
    if (value != NULL) {
      return value;
    }
    value = msClassFindMethod(instance->klass, name);
    if (value != NULL) {
      if (bind != NULL) {
        *bind = true;
      }
      return value;
    }
    return msClassFindStatic(instance->klass, name);
  }
  if (msClassIsUserDefined(L, obj)) {
    struct MsClass* klass = (struct MsClass*)obj;
    struct MsObject* value = msClassFindStatic(klass, name);
    if (value != NULL) {
      return value;
    }
    return msClassFindMethod(klass, name);
  }
  return NULL;
}

static const char* msClassObjectName(struct MsObject* obj) {
  if (msObjectTag(obj) == MS_TYPE_INSTANCE) {
    return msStringData(((struct MsInstance*)obj)->klass->name);
  }
  if (msObjectTag(obj) == MS_TYPE_CLASS) {
    return "class";
  }
  return msTypeTagName(msObjectTag(obj));
}

static struct MsObject* msClassMissingAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  msRaiseRuntimeError(L, "'%s' object has no attribute '%s'", msClassObjectName(obj), msStringData(name));
  return NULL;
}

struct MsObject* msObjGetAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  bool bind = false;
  struct MsObject* value = msClassLookupAttr(L, obj, name, &bind);
  if (value == NULL) {
    return msClassMissingAttr(L, obj, name);
  }
  return bind ? msNewBoundMethod(L, obj, value) : value;
}

MsResult msObjSetAttr(MsState* L, struct MsObject* obj, struct MsString* name,
    struct MsObject* value) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL && value != NULL);
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    msRaiseRuntimeError(L, "cannot set attribute on class object");
    return msStateErrorResult(L);
  }
  return msNameTableSet(L, &((struct MsInstance*)obj)->attrs, name, value);
}

MsResult msObjDelAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    msRaiseRuntimeError(L, "cannot set attribute on class object");
    return msStateErrorResult(L);
  }
  if (!msNameTableDelete(&((struct MsInstance*)obj)->attrs, name)) {
    msClassMissingAttr(L, obj, name);
    return msStateErrorResult(L);
  }
  return MS_OK;
}

bool msObjHasAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  return msClassLookupAttr(L, obj, name, NULL) != NULL;
}

struct MsObject* msObjLoadMethod(MsState* L, struct MsObject* obj, struct MsString* name,
    struct MsObject** receiver) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL && receiver != NULL);
  bool bind = false;
  struct MsObject* value = msClassLookupAttr(L, obj, name, &bind);
  if (value == NULL) {
    return msClassMissingAttr(L, obj, name);
  }
  *receiver = bind ? obj : msNewNil(L);
  return value;
}

static struct MsString* msClassPublicName(MsState* L, const char* name) {
  if (L == NULL || name == NULL) {
    if (L != NULL) {
      msRaiseRuntimeError(L, "attribute name must not be null");
    }
    return NULL;
  }
  struct MsString* string = msStringFromCStr(&L->heap, name);
  if (string == NULL) {
    msStateSetOom(L);
  }
  return string;
}

struct MsObject* msGetAttr(MsState* L, struct MsObject* obj, const char* name) {
  if (L == NULL) {
    return NULL;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return NULL;
  }
  struct MsString* string = msClassPublicName(L, name);
  return string == NULL ? NULL : msObjGetAttr(L, obj, string);
}

void msSetAttr(MsState* L, struct MsObject* obj, const char* name, struct MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (obj == NULL || value == NULL) {
    msRaiseRuntimeError(L, "attribute object and value must not be null");
    return;
  }
  struct MsString* string = msClassPublicName(L, name);
  if (string != NULL) {
    msObjSetAttr(L, obj, string, value);
  }
}

bool msHasAttr(MsState* L, struct MsObject* obj, const char* name) {
  if (L == NULL) {
    return false;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return false;
  }
  struct MsString* string = msClassPublicName(L, name);
  return string != NULL && msObjHasAttr(L, obj, string);
}

void msDelAttr(MsState* L, struct MsObject* obj, const char* name) {
  if (L == NULL) {
    return;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return;
  }
  struct MsString* string = msClassPublicName(L, name);
  if (string != NULL) {
    msObjDelAttr(L, obj, string);
  }
}

void msClassReleaseStorage(struct MsClass* klass) {
  MS_ASSERT(klass != NULL);
  msNameTableDestroy(NULL, &klass->methods);
  msNameTableDestroy(NULL, &klass->statics);
}

void msInstanceReleaseStorage(struct MsInstance* instance) {
  MS_ASSERT(instance != NULL);
  msNameTableDestroy(NULL, &instance->attrs);
}
