#include "object/ms_bigint.h"
#include "object/ms_class.h"

#include <limits.h>
#include <stddef.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_ctype.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_module.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

#define MS_NAMETABLE_TOMBSTONE ((struct MsString*)-1)

static const char* const msMagicNameTable[MS_MAGIC_COUNT] = {
  "__init__", "__str__", "__repr__", "__bool__", "__int__", "__float__",
  "__len__", "__iter__", "__next__", "__getitem__", "__setitem__", "__delitem__", "__contains__",
  "__eq__", "__ne__", "__lt__", "__le__", "__gt__", "__ge__", "__hash__",
  "__add__", "__sub__", "__mul__", "__truediv__", "__floordiv__", "__mod__", "__pow__",
  "__neg__", "__pos__", "__and__", "__or__", "__xor__", "__invert__", "__lshift__", "__rshift__",
  "__call__", "__enter__", "__exit__"
};

MsResult msMagicNamesInit(MsState* L) {
  MS_ASSERT(L != NULL);
  for (int i = 0; i < MS_MAGIC_COUNT; ++i) {
    L->magicNames[i] = msStringFromCStr(&L->heap, msMagicNameTable[i]);
    if (L->magicNames[i] == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
  }
  L->initName = L->magicNames[MS_MAGIC_INIT];
  return MS_OK;
}

struct MsObject* msMagicFind(MsState* L, struct MsObject* obj, MsMagicId id) {
  MS_ASSERT(L != NULL && obj != NULL && id >= 0 && id < MS_MAGIC_COUNT);
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    return NULL;
  }
  return msClassFindMethod(((struct MsInstance*)obj)->klass, L->magicNames[id]);
}

MsResult msMagicCall(MsState* L, struct MsObject* obj, MsMagicId id, int argc,
    struct MsObject** argv, struct MsObject** out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL && argc >= 0 && argc <= 2);
  MS_ASSERT(argc == 0 || argv != NULL);
  *out = NULL;
  struct MsObject* method = msMagicFind(L, obj, id);
  if (method == NULL) {
    return MS_OK;
  }
  struct MsObject* positional[3];
  positional[0] = obj;
  for (int i = 0; i < argc; ++i) {
    positional[i + 1] = argv[i];
  }
  struct MsCallArgs args = {.pos = positional, .posLen = argc + 1};
  return msVmCallObject(L, &L->main, method, &args, out);
}

MsResult msObjectLength(MsState* L, struct MsObject* obj, int64_t* out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL);
  *out = -1;
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    return MS_OK;
  }
  struct MsObject* length = NULL;
  MsResult result = msMagicCall(L, obj, MS_MAGIC_LEN, 0, NULL, &length);
  if (result != MS_OK || length == NULL) {
    return result;
  }
  if (msObjectTag(length) != MS_TYPE_INT) {
    msRaiseTypeError(L, "__len__() must return int");
    return msStateErrorResult(L);
  }
  int64_t value = 0;
  if (!msIntToInt64Checked(length, &value)) {
    msRaiseRuntimeError(L, "OverflowError: __len__() result does not fit int64");
    return msStateErrorResult(L);
  }
  if (value < 0) {
    msRaiseValueError(L, "__len__() must return a non-negative int");
    return msStateErrorResult(L);
  }
  *out = value;
  return MS_OK;
}

MsResult msObjectTruthy(MsState* L, struct MsObject* obj, bool* out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL);
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    *out = msObjectIsTruthy(obj);
    return MS_OK;
  }
  struct MsObject* truth = NULL;
  MsResult result = msMagicCall(L, obj, MS_MAGIC_BOOL, 0, NULL, &truth);
  if (result != MS_OK) {
    return result;
  }
  if (truth != NULL) {
    if (msObjectTag(truth) != MS_TYPE_BOOL) {
      msRaiseTypeError(L, "__bool__() must return bool");
      return msStateErrorResult(L);
    }
    *out = msBoolValue(truth);
    return MS_OK;
  }
  int64_t length = -1;
  result = msObjectLength(L, obj, &length);
  if (result != MS_OK) {
    return result;
  }
  *out = length < 0 || length > 0;
  return MS_OK;
}

MsResult msObjectMagicBool(MsState* L, struct MsObject* obj, MsMagicId id,
    struct MsObject* argument, bool* out, bool* found) {
  struct MsObject* result = NULL;
  MsResult status = msMagicCall(L, obj, id, 1, &argument, &result);
  if (status != MS_OK) {
    return status;
  }
  if (result == NULL) {
    *found = false;
    return MS_OK;
  }
  if (msObjectTag(result) != MS_TYPE_BOOL) {
    msRaiseTypeError(L, "%s() must return bool", msStringData(L->magicNames[id]));
    return msStateErrorResult(L);
  }
  *out = msBoolValue(result);
  *found = true;
  return MS_OK;
}

MsResult msObjectEq(MsState* L, struct MsObject* a, struct MsObject* b, bool* out) {
  MS_ASSERT(L != NULL && a != NULL && b != NULL && out != NULL);
  if (a == b) {
    *out = true;
    return MS_OK;
  }
  bool found = false;
  if (msObjectTag(a) == MS_TYPE_INSTANCE) {
    MsResult result = msObjectMagicBool(L, a, MS_MAGIC_EQ, b, out, &found);
    if (result != MS_OK || found) {
      return result;
    }
  }
  if (msObjectTag(b) == MS_TYPE_INSTANCE) {
    MsResult result = msObjectMagicBool(L, b, MS_MAGIC_EQ, a, out, &found);
    if (result != MS_OK || found) {
      return result;
    }
  }
  *out = msObjectValueEquals(L, a, b);
  return msStateErrorResult(L);
}

MsResult msObjectNe(MsState* L, struct MsObject* a, struct MsObject* b, bool* out) {
  MS_ASSERT(L != NULL && a != NULL && b != NULL && out != NULL);
  if (a == b) {
    *out = false;
    return MS_OK;
  }
  bool found = false;
  if (msObjectTag(a) == MS_TYPE_INSTANCE) {
    MsResult result = msObjectMagicBool(L, a, MS_MAGIC_NE, b, out, &found);
    if (result != MS_OK || found) {
      return result;
    }
  }
  if (msObjectTag(b) == MS_TYPE_INSTANCE) {
    MsResult result = msObjectMagicBool(L, b, MS_MAGIC_NE, a, out, &found);
    if (result != MS_OK || found) {
      return result;
    }
  }
  MsResult result = msObjectEq(L, a, b, out);
  if (result == MS_OK) {
    *out = !*out;
  }
  return result;
}

MsResult msObjectHashValue(MsState* L, struct MsObject* obj, uint32_t* out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL);
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    return msObjectHash(L, obj, out) ? MS_OK : msStateErrorResult(L);
  }
  struct MsObject* hash = NULL;
  MsResult result = msMagicCall(L, obj, MS_MAGIC_HASH, 0, NULL, &hash);
  if (result != MS_OK) {
    return result;
  }
  if (hash != NULL) {
    if (msObjectTag(hash) != MS_TYPE_INT) {
      msRaiseTypeError(L, "__hash__() must return int");
      return msStateErrorResult(L);
    }
    *out = msIntHash(hash);
    return MS_OK;
  }
  return msObjectHash(L, obj, out) ? MS_OK : msStateErrorResult(L);
}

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
  klass->type.name = name;
  klass->type.base = NULL;
  klass->type.flags = MS_TYPE_FLAG_SCRIPT_CLASS;
  msNameTableInit(&klass->methods);
  msNameTableInit(&klass->statics);
  klass->methodVersion = 0;
  klass->subclasses = NULL;
  klass->subclassCount = 0;
  klass->subclassCap = 0;
  return (struct MsObject*)klass;
}

MsResult msClassAddMethod(MsState* L, struct MsClass* klass, struct MsString* name,
    struct MsObject* fn) {
  MS_ASSERT(klass != NULL);
  MsResult result = msNameTableSet(L, &klass->methods, name, fn);
  if (result == MS_OK) {
    if (msObjectTag(fn) == MS_TYPE_FUNCTION) {
      ((struct MsFunction*)fn)->homeClass = klass;
    }
    msClassNoteMethodChanged(klass);
  }
  return result;
}

MsResult msClassAddStatic(MsState* L, struct MsClass* klass, struct MsString* name,
    struct MsObject* fn) {
  MS_ASSERT(klass != NULL);
  MsResult result = msNameTableSet(L, &klass->statics, name, fn);
  if (result == MS_OK) {
    msClassNoteMethodChanged(klass);
  }
  return result;
}

struct MsObject* msClassFindMethod(struct MsClass* klass, const struct MsString* name) {
  MS_ASSERT(klass != NULL);
  for (struct MsType* current = &klass->type; current != NULL; current = current->base) {
    if ((current->flags & MS_TYPE_FLAG_SCRIPT_CLASS) == 0) {
      continue;
    }
    struct MsClass* currentClass = (struct MsClass*)current;
    struct MsObject* method = msNameTableGet(&currentClass->methods, name);
    if (method != NULL) {
      return method;
    }
  }
  return NULL;
}

struct MsObject* msClassFindStatic(struct MsClass* klass, const struct MsString* name) {
  MS_ASSERT(klass != NULL);
  for (struct MsType* current = &klass->type; current != NULL; current = current->base) {
    if ((current->flags & MS_TYPE_FLAG_SCRIPT_CLASS) == 0) {
      continue;
    }
    struct MsClass* currentClass = (struct MsClass*)current;
    struct MsObject* method = msNameTableGet(&currentClass->statics, name);
    if (method != NULL) {
      return method;
    }
  }
  return NULL;
}

static bool msClassObjectIsCType(const struct MsObject* obj) {
  return msObjectTag(obj) == MS_TYPE_CLASS && obj->header.type != NULL
      && obj->header.type->header.tag == MS_TYPE_C_TYPE;
}

MsResult msClassSetBase(MsState* L, struct MsClass* klass, struct MsType* base) {
  MS_ASSERT(L != NULL && klass != NULL);
  if (base == &klass->type) {
    msRaiseTypeError(L, "class cannot inherit from itself");
    return msStateErrorResult(L);
  }
  if (klass->type.base != NULL && klass->type.base != base) {
    msRaiseTypeError(L, "class base is already initialized");
    return msStateErrorResult(L);
  }
  for (struct MsType* current = base; current != NULL; current = current->base) {
    if (current == &klass->type) {
      msRaiseTypeError(L, "class inheritance cycle");
      return msStateErrorResult(L);
    }
  }
  if (base != NULL && (base->flags & MS_TYPE_FLAG_SCRIPT_CLASS) == 0) {
    msRaiseTypeError(L, "built-in non-exception types cannot be base classes");
    return msStateErrorResult(L);
  }
  if (base != NULL && (base->flags & MS_TYPE_FLAG_SCRIPT_CLASS) != 0 && klass->type.base != base) {
    struct MsClass* baseClass = (struct MsClass*)base;
    if (baseClass->subclassCount == baseClass->subclassCap) {
      if (baseClass->subclassCap > INT_MAX / 2) {
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      int newCap = baseClass->subclassCap == 0 ? 4 : baseClass->subclassCap * 2;
      if ((size_t)newCap > SIZE_MAX / sizeof(*baseClass->subclasses)) {
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      struct MsClass** subclasses = msRealloc(baseClass->subclasses,
          (size_t)newCap * sizeof(*subclasses));
      if (subclasses == NULL) {
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      baseClass->subclasses = subclasses;
      baseClass->subclassCap = newCap;
    }
    baseClass->subclasses[baseClass->subclassCount++] = klass;
  }
  klass->type.base = base;
  if (base != NULL && (base->flags & MS_TYPE_FLAG_EXCEPTION) != 0) {
    klass->type.flags |= MS_TYPE_FLAG_EXCEPTION;
  }
  return MS_OK;
}

void msClassNoteMethodChanged(struct MsClass* klass) {
  MS_ASSERT(klass != NULL);
  ++klass->methodVersion;
  for (int i = 0; i < klass->subclassCount; ++i) {
    msClassNoteMethodChanged(klass->subclasses[i]);
  }
}

bool msClassIsSubclass(const struct MsObject* derived, const struct MsObject* base) {
  if (derived == NULL || base == NULL || msObjectTag(derived) != MS_TYPE_CLASS
      || msObjectTag(base) != MS_TYPE_CLASS) {
    return false;
  }
  if (derived == base) {
    return true;
  }
  if (msClassObjectIsCType(derived) || msClassObjectIsCType(base)) {
    return false;
  }
  const struct MsType* baseType = (const struct MsType*)base;
  for (const struct MsType* current = ((const struct MsType*)derived)->base;
      current != NULL; current = current->base) {
    if (current == baseType) {
      return true;
    }
  }
  return false;
}

bool msClassIsInstance(MsState* L, struct MsObject* obj, struct MsObject* classObj) {
  if (L == NULL) {
    return false;
  }
  if (obj == NULL || classObj == NULL || msObjectTag(classObj) != MS_TYPE_CLASS) {
    msRaiseTypeError(L, "instance check requires an object and a class");
    return false;
  }
  const struct MsObject* actualType = msObjectTag(obj) == MS_TYPE_INSTANCE
      ? (const struct MsObject*)((struct MsInstance*)obj)->klass
      : (const struct MsObject*)obj->header.type;
  return msClassIsSubclass(actualType, classObj);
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
  MS_UNUSED(L);
  return obj != NULL && msObjectTag(obj) == MS_TYPE_CLASS && !msClassObjectIsCType(obj)
      && (((const struct MsType*)obj)->flags & MS_TYPE_FLAG_SCRIPT_CLASS) != 0;
}

static struct MsObject* msClassFindClassAttr(struct MsClass* klass, const struct MsString* name) {
  for (struct MsType* current = &klass->type; current != NULL; current = current->base) {
    if ((current->flags & MS_TYPE_FLAG_SCRIPT_CLASS) == 0) {
      continue;
    }
    struct MsClass* currentClass = (struct MsClass*)current;
    struct MsObject* value = msNameTableGet(&currentClass->statics, name);
    if (value != NULL) {
      return value;
    }
    value = msNameTableGet(&currentClass->methods, name);
    if (value != NULL) {
      return value;
    }
  }
  return NULL;
}

static struct MsObject* msClassLookupAttr(MsState* L, struct MsObject* obj, struct MsString* name,
    bool* bind) {
  if (bind != NULL) {
    *bind = false;
  }
  if (msObjectTag(obj) == MS_TYPE_C_TYPE) {
    struct MsCType* type = msCTypeFromInstance(obj);
    struct MsObject* value = msCTypeMethod(L, type, name);
    if (value != NULL && bind != NULL) {
      *bind = true;
    }
    return value;
  }
  if (msObjectTag(obj) == MS_TYPE_INSTANCE) {
    struct MsInstance* instance = (struct MsInstance*)obj;
    struct MsObject* value = NULL;
    struct MsException* exception = msExceptionFromObject(L, obj);
    if (exception != NULL && msExceptionGetAttr(exception, name, &value)) {
      return value;
    }
    value = msNameTableGet(&instance->attrs, name);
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
  if (msObjectTag(obj) == MS_TYPE_MODULE) {
    struct MsModule* module = (struct MsModule*)obj;
    return msDictGetValue(L, module->attrs, (struct MsObject*)name);
  }
  if (msClassIsUserDefined(L, obj)) {
    return msClassFindClassAttr((struct MsClass*)obj, name);
  }
  return NULL;
}

static const char* msClassObjectName(struct MsObject* obj) {
  if (msObjectTag(obj) == MS_TYPE_C_TYPE) {
    return msStringData(msCTypeFromInstance(obj)->name);
  }
  if (msObjectTag(obj) == MS_TYPE_INSTANCE) {
    return msStringData(((struct MsInstance*)obj)->klass->type.name);
  }
  if (msObjectTag(obj) == MS_TYPE_CLASS) {
    return "class";
  }
  return msTypeTagName(msObjectTag(obj));
}

static struct MsObject* msClassMissingAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  msRaiseRuntimeError(L, "AttributeError: '%s' object has no attribute '%s'",
      msClassObjectName(obj), msStringData(name));
  return NULL;
}

static struct MsObject* msClassContainerMethod(MsState* L, struct MsObject* obj, struct MsString* name,
    bool create) {
  if (msObjectTag(obj) == MS_TYPE_LIST) {
    return msListMethod(L, name, create);
  }
  if (msObjectTag(obj) == MS_TYPE_DICT) {
    return msDictMethod(L, name, create);
  }
  if (msObjectTag(obj) == MS_TYPE_STRING) {
    return msStringMethod(L, name, create);
  }
  if (msObjectTag(obj) == MS_TYPE_ITERATOR) {
    return msIterMethod(L, name, create);
  }
  return NULL;
}

struct MsObject* msObjGetAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  struct MsObject* method = msClassContainerMethod(L, obj, name, true);
  if (method != NULL) {
    return msNewBoundMethod(L, obj, method);
  }
  if (msStateErrorResult(L) != MS_OK) {
    return NULL;
  }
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
  if (msObjectTag(obj) == MS_TYPE_MODULE) {
    struct MsModule* module = (struct MsModule*)obj;
    return msDictSetValue(L, module->attrs, (struct MsObject*)name, value);
  }
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    msRaiseRuntimeError(L, "cannot set attribute on class object");
    return msStateErrorResult(L);
  }
  struct MsException* exception = msExceptionFromObject(L, obj);
  MsResult result = MS_OK;
  if (exception != NULL && msExceptionSetAttr(L, exception, name, value, &result)) {
    return result;
  }
  return msNameTableSet(L, &((struct MsInstance*)obj)->attrs, name, value);
}

MsResult msObjDelAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  if (msObjectTag(obj) == MS_TYPE_MODULE) {
    msRaiseRuntimeError(L, "AttributeError: module attributes are read-only");
    return msStateErrorResult(L);
  }
  if (msObjectTag(obj) != MS_TYPE_INSTANCE) {
    msRaiseRuntimeError(L, "cannot set attribute on class object");
    return msStateErrorResult(L);
  }
  struct MsException* exception = msExceptionFromObject(L, obj);
  if (exception != NULL && msExceptionDelAttr(L, exception, name)) {
    return MS_OK;
  }
  if (!msNameTableDelete(&((struct MsInstance*)obj)->attrs, name)) {
    msClassMissingAttr(L, obj, name);
    return msStateErrorResult(L);
  }
  return MS_OK;
}

bool msObjHasAttr(MsState* L, struct MsObject* obj, struct MsString* name) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL);
  if (msClassContainerMethod(L, obj, name, false) != NULL) {
    return true;
  }
  return msClassLookupAttr(L, obj, name, NULL) != NULL;
}

struct MsObject* msObjLoadMethod(MsState* L, struct MsObject* obj, struct MsString* name,
    struct MsObject** receiver) {
  MS_ASSERT(L != NULL && obj != NULL && name != NULL && receiver != NULL);
  struct MsObject* method = msClassContainerMethod(L, obj, name, true);
  if (method != NULL) {
    *receiver = obj;
    return method;
  }
  if (msStateErrorResult(L) != MS_OK) {
    return NULL;
  }
  bool bind = false;
  struct MsObject* value = msClassLookupAttr(L, obj, name, &bind);
  if (value == NULL) {
    return msClassMissingAttr(L, obj, name);
  }
  *receiver = bind ? obj : msNewNil(L);
  return value;
}

static void msClassVisitTable(const struct MsNameTable* table, MsClassChildVisitor visitor,
    void* context) {
  for (int64_t i = 0; i <= table->mask; ++i) {
    if (table->entries[i].key != NULL && table->entries[i].key != MS_NAMETABLE_TOMBSTONE) {
      visitor((struct MsObject*)table->entries[i].key, context);
      if (table->entries[i].value != NULL) {
        visitor(table->entries[i].value, context);
      }
    }
  }
}

static void msClassVisitClassChildren(const struct MsClass* klass, MsClassChildVisitor visitor,
    void* context) {
  visitor((struct MsObject*)klass->type.name, context);
  if (klass->type.base != NULL) {
    visitor((struct MsObject*)klass->type.base, context);
  }
  for (int i = 0; i < klass->subclassCount; ++i) {
    visitor((struct MsObject*)klass->subclasses[i], context);
  }
  msClassVisitTable(&klass->methods, visitor, context);
  msClassVisitTable(&klass->statics, visitor, context);
}

static void msClassVisitInstanceChildren(const struct MsInstance* instance,
    MsClassChildVisitor visitor, void* context) {
  visitor((struct MsObject*)instance->klass, context);
  msClassVisitTable(&instance->attrs, visitor, context);
}

static void msClassVisitBoundChildren(const struct MsBoundMethod* method,
    MsClassChildVisitor visitor, void* context) {
  visitor(method->receiver, context);
  visitor(method->callable, context);
}

void msClassVisitChildren(MsState* L, struct MsObject* obj, MsClassChildVisitor visitor,
    void* context) {
  MS_ASSERT(L != NULL && obj != NULL && visitor != NULL);
  switch (msObjectTag(obj)) {
    case MS_TYPE_CLASS:
      if (msClassIsUserDefined(L, obj)) {
        msClassVisitClassChildren((const struct MsClass*)obj, visitor, context);
      } else {
        visitor((struct MsObject*)((struct MsType*)obj)->name, context);
      }
      break;
    case MS_TYPE_INSTANCE:
      msClassVisitInstanceChildren((const struct MsInstance*)obj, visitor, context);
      break;
    case MS_TYPE_BOUND_METHOD:
      msClassVisitBoundChildren((const struct MsBoundMethod*)obj, visitor, context);
      break;
    default:
      break;
  }
}

void msClassReleaseStorage(struct MsClass* klass) {
  MS_ASSERT(klass != NULL);
  msNameTableDestroy(NULL, &klass->methods);
  msNameTableDestroy(NULL, &klass->statics);
  msFree(klass->subclasses);
  klass->subclasses = NULL;
  klass->subclassCount = 0;
  klass->subclassCap = 0;
}

void msInstanceReleaseStorage(struct MsInstance* instance) {
  MS_ASSERT(instance != NULL);
  msNameTableDestroy(NULL, &instance->attrs);
}
