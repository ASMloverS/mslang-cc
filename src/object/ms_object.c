#include "object/ms_object.h"

#include <math.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_bigint.h"
#include "object/ms_class.h"
#include "object/ms_ctype.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_module.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static const char* const msTypeTagNames[MS_TYPE_COUNT] = {
  "MS_TYPE_NIL", "MS_TYPE_BOOL", "MS_TYPE_INT", "MS_TYPE_FLOAT",
  "MS_TYPE_STRING", "MS_TYPE_BYTES", "MS_TYPE_LIST", "MS_TYPE_TUPLE",
  "MS_TYPE_DICT", "MS_TYPE_SET", "MS_TYPE_FUNCTION", "MS_TYPE_CLASS",
  "MS_TYPE_INSTANCE", "MS_TYPE_MODULE", "MS_TYPE_CHANNEL", "MS_TYPE_COROUTINE",
  "MS_TYPE_ITERATOR", "MS_TYPE_BOUND_METHOD", "MS_TYPE_C_FUNCTION",
  "MS_TYPE_C_TYPE", "MS_TYPE_RANGE"
};

// Script-visible names per 02-types section 1. Used by msHeapInit.
static const char* const msTypeScriptNames[MS_TYPE_COUNT] = {
  "NilType", "bool", "int", "float", "str", "bytes", "list", "tuple",
  "dict", "set", "function", "type", "instance", "module", "chan",
  "coroutine", "iterator", "bound method", "cfunction", "ctype", "range"
};

const char* msTypeTagName(MsObjTag tag) {
  if (tag == MS_TYPE_PROTO) {
    return "MS_TYPE_PROTO";
  }
  if (tag < 0 || tag >= MS_TYPE_COUNT) {
    return "MS_TYPE_INVALID";
  }
  return msTypeTagNames[tag];
}

struct MsObject* msObjectAlloc(struct MsHeap* heap, MsObjTag tag, size_t size) {
  MS_ASSERT(heap != NULL && heap->state != NULL);
  MS_ASSERT(tag >= 0 && tag < MS_TYPE_COUNT);
  MS_ASSERT(size >= sizeof(struct MsObject));
  struct MsObject* obj = (struct MsObject*)msAlloc(size);
  if (obj == NULL) {
    return NULL;
  }
  obj->header.type = &heap->types[tag];
  obj->header.tag = (uint8_t)tag;
  obj->header.markColor = MS_GC_WHITE;
  obj->header.gcNext = NULL;
  if (msGcAlloc(heap->state, obj, size) != MS_OK) {
    msFree(obj);
    return NULL;
  }
  return obj;
}

static void msObjectReleaseStorage(MsState* L, struct MsObject* obj) {
  switch (obj->header.tag) {
    case MS_TYPE_CLASS:
      if (msCTypeFromObject(L, obj) == NULL) {
        msClassReleaseStorage((struct MsClass*)obj);
      }
      break;
    case MS_TYPE_C_TYPE: {
      struct MsCType* type = msCTypeFromInstance(obj);
      if (type != NULL && type->finalize != NULL) {
        type->finalize(obj);
      }
      break;
    }
    case MS_TYPE_INSTANCE:
      msInstanceReleaseStorage((struct MsInstance*)obj);
      break;
    case MS_TYPE_LIST:
      msListReleaseStorage((struct MsList*)obj);
      break;
    case MS_TYPE_DICT:
      msDictReleaseStorage((struct MsDict*)obj);
      break;
    case MS_TYPE_FUNCTION:
      msFunctionReleaseStorage((struct MsFunction*)obj);
      break;
    default:
      break;
  }
}

struct MsMarkChildrenContext {
  struct MsGc* gc;
  MsResult result;
};

static void msObjectMarkChild(struct MsObject* child, void* context) {
  struct MsMarkChildrenContext* marking = context;
  if (marking->result == MS_OK) {
    marking->result = msGcMarkObject(marking->gc, child);
  }
}

MsResult msObjTraverseProto(struct MsGc* gc, struct MsProto* proto) {
  if (proto == NULL) {
    return MS_OK;
  }
  MsResult result = msGcMarkObject(gc, (struct MsObject*)proto->name);
  if (result == MS_OK) {
    result = msGcMarkObject(gc, (struct MsObject*)proto->sourceFile);
  }
  for (int i = 0; result == MS_OK && i < proto->paramCount && proto->paramNames != NULL; ++i) {
    result = msGcMarkObject(gc, (struct MsObject*)proto->paramNames[i]);
  }
  for (int i = 0; result == MS_OK && i < proto->constsLen; ++i) {
    result = msGcMarkObject(gc, proto->consts[i]);
  }
  return result;
}

MsResult msObjTraverse(MsState* L, struct MsObject* obj) {
  MS_ASSERT(L != NULL && obj != NULL);
  struct MsGc* gc = &L->gc;
  MsResult result = MS_OK;
  switch (msObjectTag(obj)) {
    case MS_TYPE_LIST: {
      struct MsList* list = (struct MsList*)obj;
      for (int64_t i = 0; result == MS_OK && i < list->len; ++i) {
        result = msGcMarkValue(gc, list->items[i]);
      }
      break;
    }
    case MS_TYPE_DICT: {
      struct MsDict* dict = (struct MsDict*)obj;
      for (int64_t i = 0; result == MS_OK && i < dict->entriesLen; ++i) {
        if (dict->entries[i].key != NULL) {
          result = msGcMarkValue(gc, dict->entries[i].key);
          if (result == MS_OK) {
            result = msGcMarkValue(gc, dict->entries[i].value);
          }
        }
      }
      break;
    }
    case MS_TYPE_CLASS: {
      struct MsCType* type = msCTypeFromObject(L, obj);
      if (type != NULL) {
        result = msGcMarkObject(gc, (struct MsObject*)type->name);
        if (result == MS_OK) {
          result = msGcMarkObject(gc, (struct MsObject*)type->methods);
        }
        break;
      }
      struct MsMarkChildrenContext marking = {.gc = gc, .result = MS_OK};
      msClassVisitChildren(L, obj, msObjectMarkChild, &marking);
      result = marking.result;
      break;
    }
    case MS_TYPE_INSTANCE:
    case MS_TYPE_BOUND_METHOD: {
      struct MsMarkChildrenContext marking = {.gc = gc, .result = MS_OK};
      msClassVisitChildren(L, obj, msObjectMarkChild, &marking);
      result = marking.result;
      struct MsException* exception = msExceptionFromObject(L, obj);
      if (exception != NULL) {
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->message);
        }
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->cause);
        }
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->context);
        }
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->traceback);
        }
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->stringCache);
        }
        if (result == MS_OK) {
          result = msGcMarkValue(gc, exception->legacyMessage);
        }
      }
      break;
    }
    case MS_TYPE_FUNCTION: {
      struct MsFunction* function = (struct MsFunction*)obj;
      result = msGcMarkObject(gc, (struct MsObject*)function->proto);
      if (result == MS_OK) {
        result = msGcMarkObject(gc, (struct MsObject*)function->module);
      }
      if (result == MS_OK) {
        result = msGcMarkObject(gc, (struct MsObject*)function->homeClass);
      }
      for (int i = 0; result == MS_OK && i < function->defaultsLen; ++i) {
        result = msGcMarkValue(gc, function->defaults[i]);
      }
      for (int i = 0; result == MS_OK && i < function->upvalueCount; ++i) {
        struct MsUpvalue* upvalue = function->upvalues[i];
        struct MsObject* value = upvalue->location != NULL ? *upvalue->location : upvalue->closed;
        result = msGcMarkValue(gc, value);
      }
      break;
    }
    case MS_TYPE_ITERATOR: {
      struct MsIterator* iterator = (struct MsIterator*)obj;
      result = msGcMarkValue(gc, iterator->source);
      if (result == MS_OK) {
        result = msGcMarkValue(gc, iterator->aux);
      }
      break;
    }
    case MS_TYPE_C_FUNCTION:
      result = msGcMarkObject(gc, (struct MsObject*)((struct MsCFunctionObject*)obj)->name);
      break;
    case MS_TYPE_MODULE: {
      struct MsModule* module = (struct MsModule*)obj;
      result = msGcMarkObject(gc, (struct MsObject*)module->name);
      if (result == MS_OK) {
        result = msGcMarkObject(gc, (struct MsObject*)module->attrs);
      }
      break;
    }
    case MS_TYPE_PROTO:
      result = msObjTraverseProto(gc, (struct MsProto*)obj);
      break;
    default:
      break;
  }
  return result;
}

size_t msObjSize(MsState* L, const struct MsObject* obj) {
  MS_ASSERT(obj != NULL);
  switch (msObjectTag(obj)) {
    case MS_TYPE_BOOL:
      return sizeof(struct MsBool);
    case MS_TYPE_INT:
      if (msIntIsBig(obj)) {
        const struct MsBigInt* big = (const struct MsBigInt*)obj;
        return sizeof(struct MsBigInt) + big->cap * sizeof(uint32_t);
      }
      return sizeof(struct MsInt);
    case MS_TYPE_FLOAT:
      return sizeof(struct MsFloat);
    case MS_TYPE_STRING:
      return sizeof(struct MsString) + ((const struct MsString*)obj)->byteLen + 1;
    case MS_TYPE_LIST:
      return sizeof(struct MsList);
    case MS_TYPE_DICT:
      return sizeof(struct MsDict);
    case MS_TYPE_FUNCTION:
      return sizeof(struct MsFunction);
    case MS_TYPE_CLASS:
      if (msCTypeFromObject(L, obj) != NULL) {
        return sizeof(struct MsCType);
      }
      return sizeof(struct MsClass);
    case MS_TYPE_C_TYPE: {
      const struct MsCType* type = msCTypeFromInstance(obj);
      return msCInstanceDataOffset() + (type == NULL ? 0 : type->instanceSize);
    }
    case MS_TYPE_INSTANCE:
      if (msExceptionFromObject(L, (struct MsObject*)obj) != NULL) {
        return sizeof(struct MsException);
      }
      return sizeof(struct MsInstance);
    case MS_TYPE_ITERATOR:
      return sizeof(struct MsIterator);
    case MS_TYPE_RANGE:
      return sizeof(struct MsRange);
    case MS_TYPE_BOUND_METHOD:
      return sizeof(struct MsBoundMethod);
    case MS_TYPE_C_FUNCTION:
      return sizeof(struct MsCFunctionObject);
    case MS_TYPE_MODULE:
      return sizeof(struct MsModule);
    case MS_TYPE_PROTO:
      return 0;
    default:
      return sizeof(struct MsObject);
  }
}

void msObjFree(MsState* L, struct MsObject* obj) {
  MS_ASSERT(L != NULL && obj != NULL);
  if (obj->header.tag == MS_TYPE_STRING) {
    msStringInternRemove(&L->heap, (const struct MsString*)obj);
  }
  msObjectReleaseStorage(L, obj);
  msFree(obj);
}

void msObjectFree(struct MsHeap* heap, struct MsObject* obj) {
  MS_ASSERT(heap != NULL && heap->state != NULL);
  MS_ASSERT(obj != NULL);
  struct MsGc* gc = &heap->state->gc;
  struct MsObject** link = &gc->allObjects;
  while (*link != NULL && *link != obj) {
    link = &(*link)->header.gcNext;
  }
  MS_ASSERT(*link != NULL);  // freeing an unlinked object is a programming error
  if (*link == NULL) {
    return;                  // release guard
  }
  *link = obj->header.gcNext;
  --gc->objectCount;
  msObjFree(heap->state, obj);
}

void msHeapDestroy(struct MsHeap* heap) {
  if (heap == NULL) {
    return;
  }
  if (heap->state != NULL && heap->state->gc.allObjects != NULL) {
    msGcFreeAllObjects(heap->state);
  }
  msFree(heap->internSlots);
  memset(heap, 0, sizeof(*heap));
}

struct MsType* msHeapType(struct MsHeap* heap, MsObjTag tag) {
  MS_ASSERT(heap != NULL);
  MS_ASSERT(tag >= 0 && tag < MS_TYPE_COUNT);
  return &heap->types[tag];
}

MsResult msHeapInit(MsState* L, struct MsHeap* heap) {
  MS_ASSERT(L != NULL && heap != NULL);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  // Keep in sync with msTestHeapBootstrap in tests/c/test_string.c.
  heap->internSlots = (struct MsString**)msAlloc(MS_STRING_INTERN_INITIAL_CAP
                                                 * sizeof(*heap->internSlots));
  if (heap->internSlots == NULL) {
    return MS_ERROR_OOM;
  }
  heap->internCap = MS_STRING_INTERN_INITIAL_CAP;
  memset(heap->internSlots, 0, heap->internCap * sizeof(*heap->internSlots));
  // Type objects: permanent (black), unlinked, self-referential type pointer.
  for (int i = 0; i < (int)MS_TYPE_COUNT; ++i) {
    heap->types[i].header.type = &heap->types[MS_TYPE_CLASS];
    heap->types[i].header.tag = MS_TYPE_CLASS;
    heap->types[i].header.markColor = MS_GC_BLACK;
    heap->types[i].header.gcNext = NULL;
    heap->types[i].name = NULL;
    heap->types[i].base = NULL;
    heap->types[i].flags = 0;
  }
  // Type names come from the intern table; on OOM roll back in reverse
  // acquisition order via msHeapDestroy (which also re-zeroes *heap).
  for (int i = 0; i < (int)MS_TYPE_COUNT; ++i) {
    heap->types[i].name = msStringFromCStr(heap, msTypeScriptNames[i]);
    if (heap->types[i].name == NULL) {
      msHeapDestroy(heap);
      return MS_ERROR_OOM;
    }
  }
  heap->nilObject.header.type = &heap->types[MS_TYPE_NIL];
  heap->nilObject.header.tag = MS_TYPE_NIL;
  heap->nilObject.header.markColor = MS_GC_BLACK;
  heap->nilObject.header.gcNext = NULL;
  heap->trueObject.header.type = &heap->types[MS_TYPE_BOOL];
  heap->trueObject.header.tag = MS_TYPE_BOOL;
  heap->trueObject.header.markColor = MS_GC_BLACK;
  heap->trueObject.header.gcNext = NULL;
  heap->trueObject.value = true;
  heap->falseObject.header.type = &heap->types[MS_TYPE_BOOL];
  heap->falseObject.header.tag = MS_TYPE_BOOL;
  heap->falseObject.header.markColor = MS_GC_BLACK;
  heap->falseObject.header.gcNext = NULL;
  heap->falseObject.value = false;
  for (size_t i = 0; i < MS_INT_CACHE_SIZE; ++i) {
    heap->intCache[i].header.type = &heap->types[MS_TYPE_INT];
    heap->intCache[i].header.tag = MS_TYPE_INT;
    heap->intCache[i].header.markColor = MS_GC_BLACK;
    heap->intCache[i].header.gcNext = NULL;
    heap->intCache[i].repr = MS_INT_WORD;
    heap->intCache[i].value = (int64_t)MS_INT_CACHE_MIN + (int64_t)i;
  }
  return MS_OK;
}

struct MsObject* msHeapNil(struct MsHeap* heap) {
  MS_ASSERT(heap != NULL);
  return &heap->nilObject;
}

struct MsObject* msHeapBool(struct MsHeap* heap, bool value) {
  MS_ASSERT(heap != NULL);
  return value ? (struct MsObject*)&heap->trueObject : (struct MsObject*)&heap->falseObject;
}

struct MsInt* msIntNew(struct MsHeap* heap, int64_t value) {
  MS_ASSERT(heap != NULL);
  // Residency is an implementation detail (02-types section 6); the cache-hit
  // decision lives here and nowhere else.
  if (value >= MS_INT_CACHE_MIN && value <= MS_INT_CACHE_MAX) {
    return &heap->intCache[value - MS_INT_CACHE_MIN];
  }
  struct MsInt* obj = (struct MsInt*)msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  if (obj == NULL) {
    return NULL;
  }
  obj->repr = MS_INT_WORD;
  obj->value = value;
  return obj;
}

struct MsFloat* msFloatNew(struct MsHeap* heap, double value) {
  MS_ASSERT(heap != NULL);
  struct MsFloat* obj =
      (struct MsFloat*)msObjectAlloc(heap, MS_TYPE_FLOAT, sizeof(struct MsFloat));
  if (obj == NULL) {
    return NULL;
  }
  obj->value = value;
  return obj;
}

bool msIntIsWord(const struct MsObject* obj) {
  MS_ASSERT(obj != NULL && obj->header.tag == MS_TYPE_INT);
  return ((const struct MsInt*)obj)->repr == MS_INT_WORD;
}

int64_t msIntWordValue(const struct MsObject* obj) {
  MS_ASSERT(obj != NULL && obj->header.tag == MS_TYPE_INT);
  MS_ASSERT(msIntIsWord(obj));
  return ((const struct MsInt*)obj)->value;
}

double msFloatValue(const struct MsObject* obj) {
  MS_ASSERT(obj != NULL && obj->header.tag == MS_TYPE_FLOAT);
  return ((const struct MsFloat*)obj)->value;
}

bool msBoolValue(const struct MsObject* obj) {
  MS_ASSERT(obj != NULL && obj->header.tag == MS_TYPE_BOOL);
  return ((const struct MsBool*)obj)->value;
}

// splitmix64 finalizer: well-mixed 64 -> 32 bit reduction.
uint32_t msObjectHashMix64(uint64_t x) {
  x ^= x >> 30;
  x *= 0xbf58476d1ce4e5b9ULL;
  x ^= x >> 27;
  x *= 0x94d049bb133111ebULL;
  x ^= x >> 31;
  return (uint32_t)x;
}

bool msObjectValueEquals(MsState* L, const struct MsObject* a, const struct MsObject* b) {
  if (a == b) {
    // Identity fast path (interning residency) -- but NaN is unequal even to
    // itself (02-types section 3.2), so floats take the value compare here.
    if (a != NULL && a->header.tag == MS_TYPE_FLOAT) {
      double v = ((const struct MsFloat*)a)->value;
      return v == v;
    }
    return true;
  }
  if (a == NULL || b == NULL) {
    return false;
  }
  if (a->header.tag != b->header.tag) {
    const struct MsBool* boolSide = NULL;
    const struct MsObject* other = NULL;
    if (a->header.tag == MS_TYPE_BOOL) {
      boolSide = (const struct MsBool*)a;
      other = b;
    } else if (b->header.tag == MS_TYPE_BOOL) {
      boolSide = (const struct MsBool*)b;
      other = a;
    }
    if (boolSide != NULL) {
      if (other->header.tag == MS_TYPE_INT) {
        int comparison = 0;
        return msIntCompareDouble(other, boolSide->value ? 1.0 : 0.0, &comparison)
            && comparison == 0;
      }
      if (other->header.tag == MS_TYPE_FLOAT) {
        return (boolSide->value ? 1.0 : 0.0) == ((const struct MsFloat*)other)->value;
      }
      return false;
    }
    const struct MsObject* intSide;
    const struct MsFloat* floatSide;
    if (a->header.tag == MS_TYPE_INT && b->header.tag == MS_TYPE_FLOAT) {
      intSide = a;
      floatSide = (const struct MsFloat*)b;
    } else if (a->header.tag == MS_TYPE_FLOAT && b->header.tag == MS_TYPE_INT) {
      intSide = b;
      floatSide = (const struct MsFloat*)a;
    } else {
      return false;
    }
    int comparison = 0;
    return msIntCompareDouble(intSide, floatSide->value, &comparison) && comparison == 0;
  }
  switch (a->header.tag) {
    case MS_TYPE_NIL:
      return true;
    case MS_TYPE_BOOL:
      return ((const struct MsBool*)a)->value == ((const struct MsBool*)b)->value;
    case MS_TYPE_INT:
      return msIntCompare(a, b) == 0;
    case MS_TYPE_FLOAT:
      return ((const struct MsFloat*)a)->value == ((const struct MsFloat*)b)->value;
    case MS_TYPE_STRING:
      return msStringEquals((const struct MsString*)a, (const struct MsString*)b);
    case MS_TYPE_LIST:
      return msListEqual(L, (struct MsList*)a, (struct MsList*)b);
    case MS_TYPE_DICT:
      return msDictEqual(L, (struct MsDict*)a, (struct MsDict*)b);
    default:
      return false;
  }
}

bool msObjectHash(MsState* L, const struct MsObject* obj, uint32_t* out) {
  MS_ASSERT(L != NULL && obj != NULL && out != NULL);
  switch (obj->header.tag) {
    case MS_TYPE_NIL:
      *out = 0x27d4eb2fu;
      return true;
    case MS_TYPE_BOOL:
      *out = msObjectHashMix64(((const struct MsBool*)obj)->value ? 1u : 0u);
      return true;
    case MS_TYPE_INT:
      *out = msIntHash(obj);
      return true;
    case MS_TYPE_FLOAT: {
      double v = ((const struct MsFloat*)obj)->value;
      if (v >= -9223372036854775808.0 && v < 9223372036854775808.0) {
        int64_t iv = (int64_t)v;
        if ((double)iv == v) {
          *out = msObjectHashMix64((uint64_t)iv);
          return true;
        }
      }
      if (isfinite(v) && trunc(v) == v) {
        int exponent = 0;
        double fraction = frexp(fabs(v), &exponent);
        uint64_t significand = (uint64_t)ldexp(fraction, 53);
        int shift = exponent - 53;
        uint64_t low = shift >= 64 ? 0 : significand << shift;
        if (signbit(v)) {
          low = 0 - low;
        }
        *out = msObjectHashMix64(low);
        return true;
      }
      uint64_t bits;
      memcpy(&bits, &v, sizeof(bits));
      *out = msObjectHashMix64(bits);
      return true;
    }
    case MS_TYPE_STRING:
      *out = ((const struct MsString*)obj)->hash;
      return true;
    case MS_TYPE_CLASS:
    case MS_TYPE_INSTANCE:
      *out = msObjectHashMix64((uint64_t)(uintptr_t)obj);
      return true;
    default: {
      const struct MsString* typeName = msHeapType(&L->heap, msObjectTag(obj))->name;
      msRaiseTypeError(L, "unhashable type: '%s'", msStringData(typeName));
      return false;
    }
  }
}

bool msObjectIsTruthy(const struct MsObject* obj) {
  MS_ASSERT(obj != NULL);
  switch (obj->header.tag) {
    case MS_TYPE_NIL:
      return false;
    case MS_TYPE_BOOL:
      return ((const struct MsBool*)obj)->value;
    case MS_TYPE_INT:
      return msIntIsBig(obj) || ((const struct MsInt*)obj)->value != 0;
    case MS_TYPE_FLOAT:
      return ((const struct MsFloat*)obj)->value != 0.0;
    case MS_TYPE_STRING:
      return ((const struct MsString*)obj)->byteLen != 0;
    case MS_TYPE_LIST:
      return msListLen((const struct MsList*)obj) != 0;
    case MS_TYPE_DICT:
      return msDictLen((const struct MsDict*)obj) != 0;
    default:
      return true;
  }
}
