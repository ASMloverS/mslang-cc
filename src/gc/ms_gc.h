#ifndef MSLANG_SRC_GC_MS_GC_H_
#define MSLANG_SRC_GC_MS_GC_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/state.h>

struct MsCoroutine;

typedef enum {
  MS_GC_WHITE = 0,
  MS_GC_BLACK = 1
} MsGcColor;

#define MS_GC_DEFAULT_THRESHOLD_BYTES (1024u * 1024u)
#define MS_GC_MIN_THRESHOLD_BYTES MS_GC_DEFAULT_THRESHOLD_BYTES
#define MS_GC_GROW_PERCENT 100
#define MS_GC_MARK_STEP_BUDGET 256

struct MsGcStats {
  size_t objectCount;
  size_t allocBytes;
  size_t thresholdBytes;
  size_t lastLiveBytes;
  uint64_t collectCount;
};

struct MsGc {
  struct MsObject* allObjects;
  struct MsObject** markStack;
  size_t markStackCount;
  size_t markStackCapacity;
  struct MsObject** roots;
  size_t rootCount;
  size_t rootCapacity;
  size_t objectCount;
  size_t allocBytes;
  size_t thresholdBytes;
  size_t lastLiveBytes;
  int disableCount;
  uint64_t collectCount;
  uint64_t markGeneration;
};

void msGcInit(struct MsGc* gc);
void msGcDestroy(struct MsGc* gc);
void msGcFreeAllObjects(MsState* L);
MsResult msGcAlloc(MsState* L, struct MsObject* obj, size_t sizeBytes);
void msGcAccountAlloc(struct MsGc* gc, size_t bytes);
MsResult msGcCollect(MsState* L);
MsResult msGcMarkRoots(MsState* L);
MsResult msGcMarkCoroutine(MsState* L, struct MsCoroutine* co);
MsResult msGcMarkObject(struct MsGc* gc, struct MsObject* obj);

static inline MsResult msGcMarkValue(struct MsGc* gc, struct MsObject* value) {
  return msGcMarkObject(gc, value);
}

MsResult msGcMarkStep(MsState* L, size_t budget, bool* done);
void msGcSweep(MsState* L);
MsResult msGcRootPush(MsState* L, struct MsObject* obj);
void msGcRootPop(MsState* L);
void msGcDisable(MsState* L);
void msGcEnable(MsState* L);
void msGcGetStats(const MsState* L, struct MsGcStats* out);

#endif  // MSLANG_SRC_GC_MS_GC_H_
