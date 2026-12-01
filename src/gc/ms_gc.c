#include "gc/ms_gc.h"

#include <stdint.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_object.h"
#include "vm/ms_state_internal.h"

void msGcInit(struct MsGc* gc) {
  MS_ASSERT(gc != NULL);
  *gc = (struct MsGc){
    .thresholdBytes = MS_GC_DEFAULT_THRESHOLD_BYTES,
    .markGeneration = 1,
  };
}

void msGcDestroy(struct MsGc* gc) {
  MS_ASSERT(gc != NULL);
  MS_ASSERT(gc->allObjects == NULL);
  msFree(gc->markStack);
  msFree(gc->roots);
  *gc = (struct MsGc){
    .thresholdBytes = MS_GC_DEFAULT_THRESHOLD_BYTES,
    .markGeneration = 1,
  };
}

void msGcFreeAllObjects(MsState* L) {
  MS_ASSERT(L != NULL);
  struct MsObject* obj = L->gc.allObjects;
  L->gc.allObjects = NULL;
  L->gc.objectCount = 0;
  while (obj != NULL) {
    struct MsObject* next = obj->header.gcNext;
    msObjFree(L, obj);
    obj = next;
  }
  L->gc.allocBytes = 0;
}

MsResult msGcAlloc(MsState* L, struct MsObject* obj, size_t sizeBytes) {
  MS_ASSERT(L != NULL && obj != NULL && sizeBytes > 0);
  if (L->gc.disableCount == 0 && L->gc.allocBytes >= L->gc.thresholdBytes) {
    MsResult result = msGcCollect(L);
    if (result != MS_OK) {
      return result;
    }
  }
  obj->header.markColor = MS_GC_WHITE;
  obj->header.gcNext = L->gc.allObjects;
  L->gc.allObjects = obj;
  ++L->gc.objectCount;
  msGcAccountAlloc(&L->gc, sizeBytes);
  return MS_OK;
}

void msGcAccountAlloc(struct MsGc* gc, size_t bytes) {
  MS_ASSERT(gc != NULL);
  gc->allocBytes = bytes > SIZE_MAX - gc->allocBytes ? SIZE_MAX : gc->allocBytes + bytes;
}

static MsResult msGcGrowMarkStack(struct MsGc* gc) {
  if (gc->markStackCapacity > SIZE_MAX / 2) {
    return MS_ERROR_OOM;
  }
  size_t newCapacity = gc->markStackCapacity == 0 ? 8 : gc->markStackCapacity * 2;
  if (newCapacity > SIZE_MAX / sizeof(*gc->markStack)) {
    return MS_ERROR_OOM;
  }
  struct MsObject** stack = msRealloc(gc->markStack, newCapacity * sizeof(*stack));
  if (stack == NULL) {
    return MS_ERROR_OOM;
  }
  gc->markStack = stack;
  gc->markStackCapacity = newCapacity;
  return MS_OK;
}

MsResult msGcMarkObject(struct MsGc* gc, struct MsObject* obj) {
  MS_ASSERT(gc != NULL);
  if (obj == NULL) {
    return MS_OK;
  }
  bool isProto = obj->header.tag == MS_TYPE_PROTO;
  if (isProto && ((struct MsProto*)obj)->markGeneration == gc->markGeneration) {
    return MS_OK;
  }
  if (!isProto && obj->header.markColor != MS_GC_WHITE) {
    return MS_OK;
  }
  if (gc->markStackCount == gc->markStackCapacity) {
    MsResult result = msGcGrowMarkStack(gc);
    if (result != MS_OK) {
      return result;
    }
  }
  if (isProto) {
    ((struct MsProto*)obj)->markGeneration = gc->markGeneration;
  }
  obj->header.markColor = MS_GC_BLACK;
  gc->markStack[gc->markStackCount++] = obj;
  return MS_OK;
}

MsResult msGcMarkStep(MsState* L, size_t budget, bool* done) {
  MS_ASSERT(L != NULL && done != NULL);
  *done = false;
  size_t processed = 0;
  while (processed < budget && L->gc.markStackCount > 0) {
    struct MsObject* obj = L->gc.markStack[--L->gc.markStackCount];
    MsResult result = msObjTraverse(L, obj);
    if (result != MS_OK) {
      msStateSetOom(L);
      return result;
    }
    ++processed;
  }
  *done = L->gc.markStackCount == 0;
  return MS_OK;
}

MsResult msGcMarkCoroutine(MsState* L, struct MsCoroutine* co) {
  MS_ASSERT(L != NULL && co != NULL);
  MsResult result = MS_OK;
  for (int i = 0; result == MS_OK && i < co->frameCount; ++i) {
    struct MsCallFrame* frame = &co->frames[i];
    result = msGcMarkObject(&L->gc, (struct MsObject*)frame->function);
    if (result == MS_OK) {
      result = msGcMarkObject(&L->gc, (struct MsObject*)frame->proto);
    }
    if (result == MS_OK) {
      result = msGcMarkObject(&L->gc, (struct MsObject*)frame->module);
    }
    for (int j = 0; result == MS_OK && j < frame->upvalueCount; ++j) {
      struct MsUpvalue* upvalue = frame->upvalues[j];
      struct MsObject* value = upvalue->location != NULL ? *upvalue->location : upvalue->closed;
      result = msGcMarkValue(&L->gc, value);
    }
  }
  for (int i = 0; result == MS_OK && i < co->stackTop; ++i) {
    result = msGcMarkValue(&L->gc, co->stack[i]);
  }
  for (int i = 0; result == MS_OK && i < co->scratchLen; ++i) {
    result = msGcMarkValue(&L->gc, co->scratch[i]);
  }
  return result;
}

MsResult msGcMarkRoots(MsState* L) {
  MS_ASSERT(L != NULL);
  MsResult result = msGcMarkCoroutine(L, &L->main);
  for (int i = 0; result == MS_OK && i < L->globalsLen; ++i) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->globals[i].name);
    if (result == MS_OK) {
      result = msGcMarkValue(&L->gc, L->globals[i].value);
    }
  }
  if (result == MS_OK) {
    result = msGcMarkObject(&L->gc, L->modules);
  }
  if (result == MS_OK) {
    result = msGcMarkObject(&L->gc, L->mainModule);
  }
  if (result == MS_OK) {
    result = msGcMarkObject(&L->gc, L->cTypes);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->exceptionTypes); ++i) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->exceptionTypes[i]);
  }
  for (int i = 0; result == MS_OK && i < MS_TYPE_COUNT; ++i) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)&L->heap.types[i]);
    if (result == MS_OK) {
      result = msGcMarkObject(&L->gc, (struct MsObject*)L->heap.types[i].name);
    }
  }
  for (size_t i = 0; result == MS_OK && i < L->gc.rootCount; ++i) {
    result = msGcMarkValue(&L->gc, L->gc.roots[i]);
  }
  if (result == MS_OK) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->error);
  }
  if (result == MS_OK) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->initName);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->magicNames); ++i) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->magicNames[i]);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->listMethods); ++i) {
    result = msGcMarkValue(&L->gc, L->listMethods[i]);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->dictMethods); ++i) {
    result = msGcMarkValue(&L->gc, L->dictMethods[i]);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->stringMethods); ++i) {
    result = msGcMarkValue(&L->gc, L->stringMethods[i]);
  }
  for (size_t i = 0; result == MS_OK && i < MS_ARRAY_LEN(L->iteratorMethods); ++i) {
    result = msGcMarkValue(&L->gc, L->iteratorMethods[i]);
  }
  for (size_t i = 0; result == MS_OK && i < L->heap.internCap; ++i) {
    result = msGcMarkObject(&L->gc, (struct MsObject*)L->heap.internSlots[i]);
  }
  if (result == MS_OK) {
    result = msGcMarkValue(&L->gc, msHeapNil(&L->heap));
  }
  if (result == MS_OK) {
    result = msGcMarkValue(&L->gc, msHeapBool(&L->heap, true));
  }
  if (result == MS_OK) {
    result = msGcMarkValue(&L->gc, msHeapBool(&L->heap, false));
  }
  for (size_t i = 0; result == MS_OK && i < MS_INT_CACHE_SIZE; ++i) {
    result = msGcMarkValue(&L->gc, (struct MsObject*)&L->heap.intCache[i]);
  }
  return result;
}

void msGcSweep(MsState* L) {
  MS_ASSERT(L != NULL);
  struct MsGc* gc = &L->gc;
  struct MsObject** link = &gc->allObjects;
  size_t liveBytes = 0;
  while (*link != NULL) {
    struct MsObject* obj = *link;
    if (obj->header.markColor == MS_GC_WHITE) {
      *link = obj->header.gcNext;
      --gc->objectCount;
      msObjFree(L, obj);
    } else {
      obj->header.markColor = MS_GC_WHITE;
      liveBytes += msObjSize(L, obj);
      link = &obj->header.gcNext;
    }
  }
  gc->lastLiveBytes = liveBytes;
  gc->allocBytes = 0;
  ++gc->collectCount;
  size_t target = SIZE_MAX;
  if (liveBytes <= SIZE_MAX / (100 + MS_GC_GROW_PERCENT)) {
    target = liveBytes * (100 + MS_GC_GROW_PERCENT) / 100;
  }
  gc->thresholdBytes = target < MS_GC_MIN_THRESHOLD_BYTES ? MS_GC_MIN_THRESHOLD_BYTES : target;
}

MsResult msGcCollect(MsState* L) {
  MS_ASSERT(L != NULL);
  ++L->gc.markGeneration;
  for (struct MsObject* obj = L->gc.allObjects; obj != NULL; obj = obj->header.gcNext) {
    obj->header.markColor = MS_GC_WHITE;
  }
  L->gc.markStackCount = 0;
  MsResult result = msGcMarkRoots(L);
  bool done = false;
  while (result == MS_OK && !done) {
    result = msGcMarkStep(L, MS_GC_MARK_STEP_BUDGET, &done);
  }
  if (result != MS_OK) {
    msStateSetOom(L);
    return result;
  }
  msGcSweep(L);
  return MS_OK;
}

MsResult msGcRootPush(MsState* L, struct MsObject* obj) {
  MS_ASSERT(L != NULL);
  struct MsGc* gc = &L->gc;
  if (gc->rootCount == gc->rootCapacity) {
    if (gc->rootCapacity > SIZE_MAX / 2) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    size_t newCapacity = gc->rootCapacity == 0 ? 8 : gc->rootCapacity * 2;
    if (newCapacity > SIZE_MAX / sizeof(*gc->roots)) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    struct MsObject** roots = msRealloc(gc->roots, newCapacity * sizeof(*roots));
    if (roots == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    gc->roots = roots;
    gc->rootCapacity = newCapacity;
  }
  gc->roots[gc->rootCount++] = obj;
  return MS_OK;
}

void msGcRootPop(MsState* L) {
  MS_ASSERT(L != NULL && L->gc.rootCount > 0);
  if (L == NULL || L->gc.rootCount == 0) {
    return;
  }
  L->gc.roots[--L->gc.rootCount] = NULL;
}

void msGcDisable(MsState* L) {
  MS_ASSERT(L != NULL);
  ++L->gc.disableCount;
}

void msGcEnable(MsState* L) {
  MS_ASSERT(L != NULL && L->gc.disableCount > 0);
  if (L->gc.disableCount <= 0) {
    return;
  }
  --L->gc.disableCount;
  if (L->gc.disableCount == 0 && L->gc.allocBytes >= L->gc.thresholdBytes) {
    (void)msGcCollect(L);
  }
}

void msGcGetStats(const MsState* L, struct MsGcStats* out) {
  MS_ASSERT(L != NULL && out != NULL);
  *out = (struct MsGcStats){
    .objectCount = L->gc.objectCount,
    .allocBytes = L->gc.allocBytes,
    .thresholdBytes = L->gc.thresholdBytes,
    .lastLiveBytes = L->gc.lastLiveBytes,
    .collectCount = L->gc.collectCount,
  };
}
