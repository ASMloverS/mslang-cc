#include "gc/ms_gc.h"

#include <stdint.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_object.h"
#include "vm/ms_state_internal.h"

void msGcInit(struct MsGc* gc) {
  MS_ASSERT(gc != NULL);
  *gc = (struct MsGc){.thresholdBytes = MS_GC_DEFAULT_THRESHOLD_BYTES};
}

void msGcDestroy(struct MsGc* gc) {
  MS_ASSERT(gc != NULL);
  MS_ASSERT(gc->allObjects == NULL);
  msFree(gc->markStack);
  msFree(gc->roots);
  *gc = (struct MsGc){.thresholdBytes = MS_GC_DEFAULT_THRESHOLD_BYTES};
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
  if (obj == NULL || obj->header.markColor != MS_GC_WHITE) {
    return MS_OK;
  }
  if (obj->header.tag == MS_TYPE_PROTO) {
    return msObjTraverseProto(gc, (struct MsProto*)obj);
  }
  if (gc->markStackCount == gc->markStackCapacity) {
    MsResult result = msGcGrowMarkStack(gc);
    if (result != MS_OK) {
      return result;
    }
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

MsResult msGcCollect(MsState* L) {
  MS_ASSERT(L != NULL);
  return MS_OK;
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
