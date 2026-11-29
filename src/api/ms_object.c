#include <mslang/object.h>

#include <math.h>
#include <string.h>

#include "core/ms_memory.h"

// Public and internal tags share enumerator spellings but have different values.
#define MS_TYPE_NIL MS_INTERNAL_TYPE_NIL
#define MS_TYPE_BOOL MS_INTERNAL_TYPE_BOOL
#define MS_TYPE_INT MS_INTERNAL_TYPE_INT
#define MS_TYPE_FLOAT MS_INTERNAL_TYPE_FLOAT
#define MS_TYPE_LIST MS_INTERNAL_TYPE_LIST
#define MS_TYPE_DICT MS_INTERNAL_TYPE_DICT
#define MS_TYPE_FUNCTION MS_INTERNAL_TYPE_FUNCTION
#define MS_TYPE_CLASS MS_INTERNAL_TYPE_CLASS
#define MS_TYPE_INSTANCE MS_INTERNAL_TYPE_INSTANCE
#define MS_TYPE_C_FUNCTION MS_INTERNAL_TYPE_C_FUNCTION
#define MS_TYPE_MODULE MS_INTERNAL_TYPE_MODULE
#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"
#undef MS_TYPE_MODULE
#undef MS_TYPE_C_FUNCTION
#undef MS_TYPE_INSTANCE
#undef MS_TYPE_CLASS
#undef MS_TYPE_FUNCTION
#undef MS_TYPE_DICT
#undef MS_TYPE_LIST
#undef MS_TYPE_FLOAT
#undef MS_TYPE_INT
#undef MS_TYPE_BOOL
#undef MS_TYPE_NIL

struct MsObject* msNewNil(MsState* L) {
  return L == NULL ? NULL : msHeapNil(&L->heap);
}

struct MsObject* msNewBool(MsState* L, bool value) {
  return L == NULL ? NULL : msHeapBool(&L->heap, value);
}

struct MsObject* msNewInt(MsState* L, int64_t value) {
  if (L == NULL) {
    return NULL;
  }
  struct MsObject* object = (struct MsObject*)msIntNew(&L->heap, value);
  if (object == NULL) {
    msStateSetOom(L);
  }
  return object;
}

struct MsObject* msNewFloat(MsState* L, double value) {
  if (L == NULL) {
    return NULL;
  }
  struct MsObject* object = (struct MsObject*)msFloatNew(&L->heap, value);
  if (object == NULL) {
    msStateSetOom(L);
  }
  return object;
}

struct MsObject* msNewStringN(MsState* L, const char* data, size_t len) {
  if (L == NULL) {
    return NULL;
  }
  if (data == NULL && len > 0) {
    msRaiseTypeError(L, "msNewStringN() data must not be null");
    return NULL;
  }
  struct MsObject* object = (struct MsObject*)msStringNew(&L->heap, data, len);
  if (object == NULL) {
    msStateSetOom(L);
  }
  return object;
}

struct MsObject* msNewString(MsState* L, const char* utf8) {
  if (L == NULL) {
    return NULL;
  }
  if (utf8 == NULL) {
    msRaiseTypeError(L, "msNewString() string must not be null");
    return NULL;
  }
  return msNewStringN(L, utf8, strlen(utf8));
}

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
  struct MsList* list = (struct MsList*)msObjectAlloc(&L->heap, MS_INTERNAL_TYPE_LIST, sizeof(struct MsList));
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

struct MsObject* msNewDict(MsState* L) {
  if (L == NULL) {
    return NULL;
  }
  struct MsDict* dict = (struct MsDict*)msObjectAlloc(&L->heap, MS_INTERNAL_TYPE_DICT, sizeof(struct MsDict));
  if (dict == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  dict->entries = NULL;
  dict->entriesLen = 0;
  dict->used = 0;
  dict->fill = 0;
  dict->indices = NULL;
  dict->mask = -1;
  dict->mutationVersion = 0;
  return (struct MsObject*)dict;
}

MsTypeTag msTypeOf(MsObject* obj) {
  if (obj == NULL) {
    return MS_TYPE_NIL;
  }
  switch (msObjectTag(obj)) {
    case MS_INTERNAL_TYPE_NIL:
      return MS_TYPE_NIL;
    case MS_INTERNAL_TYPE_BOOL:
      return MS_TYPE_BOOL;
    case MS_INTERNAL_TYPE_INT:
      return MS_TYPE_INT;
    case MS_INTERNAL_TYPE_FLOAT:
      return MS_TYPE_FLOAT;
    case MS_TYPE_STRING:
      return MS_TYPE_STR;
    case MS_INTERNAL_TYPE_LIST:
      return MS_TYPE_LIST;
    case MS_INTERNAL_TYPE_DICT:
      return MS_TYPE_DICT;
    case MS_INTERNAL_TYPE_FUNCTION:
    case MS_TYPE_BOUND_METHOD:
      return MS_TYPE_FUNCTION;
    case MS_INTERNAL_TYPE_C_FUNCTION:
      return MS_TYPE_C_FUNCTION;
    case MS_INTERNAL_TYPE_CLASS:
      return MS_TYPE_CLASS;
    case MS_TYPE_C_TYPE:
      return MS_TYPE_INSTANCE;
    case MS_INTERNAL_TYPE_INSTANCE:
      return MS_TYPE_INSTANCE;
    case MS_INTERNAL_TYPE_MODULE:
      return MS_TYPE_MODULE;
    default:
      return MS_TYPE_NIL;
  }
}

bool msIsNil(MsObject* obj) {
  return obj == NULL || msObjectTag(obj) == MS_INTERNAL_TYPE_NIL;
}

bool msIsInstance(MsState* L, MsObject* obj, MsObject* classObj) {
  if (L == NULL) {
    return false;
  }
  if (obj == NULL || classObj == NULL || msObjectTag(classObj) != MS_INTERNAL_TYPE_CLASS) {
    msRaiseTypeError(L, "msIsInstance() requires an object and a class");
    return false;
  }
  const struct MsObject* actualType = msObjectTag(obj) == MS_INTERNAL_TYPE_INSTANCE
      ? (const struct MsObject*)((struct MsInstance*)obj)->klass
      : (const struct MsObject*)obj->header.type;
  return msClassIsSubclass(actualType, classObj);
}

bool msAsBool(MsState* L, MsObject* obj) {
  if (L == NULL) {
    return false;
  }
  if (obj == NULL) {
    msRaiseTypeError(L, "msAsBool() requires an object");
    return false;
  }
  bool truthy = false;
  if (msObjectTruthy(L, obj, &truthy) != MS_OK) {
    return false;
  }
  return truthy;
}

int64_t msAsInt(MsState* L, MsObject* obj) {
  if (L == NULL) {
    return 0;
  }
  if (obj != NULL && msObjectTag(obj) == MS_INTERNAL_TYPE_INT) {
    return msIntWordValue(obj);
  }
  if (obj != NULL && msObjectTag(obj) == MS_INTERNAL_TYPE_FLOAT) {
    double value = msFloatValue(obj);
    if (isfinite(value) && value >= -9223372036854775808.0 && value < 9223372036854775808.0) {
      return (int64_t)value;
    }
  }
  msRaiseTypeError(L, "msAsInt() requires an int or a finite in-range float");
  return 0;
}

double msAsFloat(MsState* L, MsObject* obj) {
  if (L == NULL) {
    return 0.0;
  }
  if (obj != NULL && msObjectTag(obj) == MS_INTERNAL_TYPE_INT) {
    return (double)msIntWordValue(obj);
  }
  if (obj != NULL && msObjectTag(obj) == MS_INTERNAL_TYPE_FLOAT) {
    return msFloatValue(obj);
  }
  msRaiseTypeError(L, "msAsFloat() requires an int or float");
  return 0.0;
}

const char* msAsCString(MsState* L, MsObject* obj) {
  if (L != NULL && obj != NULL && msObjectTag(obj) == MS_INTERNAL_TYPE_INSTANCE) {
    struct MsException* exception = msExceptionFromObject(L, obj);
    if (exception != NULL) {
      size_t rootDepth = L->gc.rootCount;
      if (msGcRootPush(L, obj) != MS_OK) {
        return NULL;
      }
      struct MsObject* text = msExceptionStr(L, exception);
      while (L->gc.rootCount > rootDepth) {
        msGcRootPop(L);
      }
      return text == NULL ? NULL : msStringData((struct MsString*)text);
    }
  }
  if (L == NULL || obj == NULL || msObjectTag(obj) != MS_TYPE_STRING) {
    if (L != NULL) {
      msRaiseTypeError(L, "msAsCString() requires a string");
    }
    return NULL;
  }
  return msStringData((struct MsString*)obj);
}

size_t msStringLen(MsObject* strObj) {
  if (strObj == NULL || msObjectTag(strObj) != MS_TYPE_STRING) {
    return 0;
  }
  return msStringByteLen((struct MsString*)strObj);
}
