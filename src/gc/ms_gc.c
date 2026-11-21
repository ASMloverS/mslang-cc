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
