#include <stdio.h>
#include <string.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "ms_test.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

MS_TEST(gc, initAndRegisterObjects) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsGcStats before;
  msGcGetStats(L, &before);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, before.thresholdBytes);
  MS_ASSERT_EQ(0, before.collectCount);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_EQ(0, L->gc.markStackCount);
  struct MsObject* first = msNewInt(L, 5000);
  struct MsObject* second = msNewInt(L, 5001);
  MS_ASSERT_TRUE(first != NULL && second != NULL);
  MS_ASSERT_TRUE(L->gc.allObjects == second);
  MS_ASSERT_TRUE(second->header.gcNext == first);
  MS_ASSERT_EQ(MS_GC_WHITE, first->header.markColor);
  struct MsGcStats after;
  msGcGetStats(L, &after);
  MS_ASSERT_EQ(before.objectCount + 2, after.objectCount);
  MS_ASSERT_EQ(before.allocBytes + 2 * sizeof(struct MsInt), after.allocBytes);
  msCloseState(L);
  struct MsMemStats memory;
  msMemGetStats(&memory);
  MS_ASSERT_EQ(0, memory.liveBlocks);
}

MS_TEST(gc, marksNestedGraphWithBudget) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* outer = msNewList(L, 0);
  struct MsObject* inner = msNewList(L, 0);
  char bytes[41];
  memset(bytes, 'x', 40);
  bytes[40] = '\0';
  struct MsObject* string = (struct MsObject*)msStringNew(&L->heap, bytes, 40);
  MS_ASSERT_TRUE(outer != NULL && inner != NULL && string != NULL);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)outer, inner));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)inner, string));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
  MS_ASSERT_EQ(MS_GC_BLACK, outer->header.markColor);
  bool done = false;
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(!done);
  MS_ASSERT_EQ(MS_GC_BLACK, inner->header.markColor);
  MS_ASSERT_EQ(MS_GC_WHITE, string->header.markColor);
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(!done);
  MS_ASSERT_EQ(MS_GC_BLACK, string->header.markColor);
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(done);
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, NULL));
  msCloseState(L);
}

MS_TEST(gc, cyclicGraphMarkingTerminates) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* first = msNewList(L, 0);
  struct MsObject* second = msNewList(L, 0);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)first, second));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)second, first));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, first));
  bool done = false;
  int steps = 0;
  while (!done && steps < 4) {
    MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
    ++steps;
  }
  MS_ASSERT_TRUE(done);
  MS_ASSERT_EQ(2, steps);
  msCloseState(L);
}

MS_TEST(gc, collectsOnlyUnreachableObjects) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsString* globalName = msStringFromCStr(&L->heap, "rooted_global");
  struct MsObject* globalValue = msNewInt(L, 6000);
  MS_ASSERT_EQ(MS_OK, msStateSetGlobal(L, globalName, globalValue));
  L->main.stack = msAlloc(2 * sizeof(*L->main.stack));
  MS_ASSERT_TRUE(L->main.stack != NULL);
  L->main.stackCap = 2;
  struct MsObject* stackValue = msNewInt(L, 6001);
  L->main.stack[L->main.stackTop++] = stackValue;
  struct MsObject* explicitValue = msNewInt(L, 6002);
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, explicitValue));
  struct MsObject* cachedMethod = msNewInt(L, 6003);
  L->listMethods[0] = cachedMethod;
  char errorBytes[41];
  memset(errorBytes, 'e', 40);
  msStateSetError(L, MS_ERROR_RUNTIME, errorBytes, 40);
  struct MsString* error = L->error;
  struct MsString* interned = msStringFromCStr(&L->heap, "gc_interned_root");

  struct MsObject* cycleA = msNewList(L, 0);
  struct MsObject* cycleB = msNewList(L, 0);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)cycleA, cycleB));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)cycleB, cycleA));
  char garbageBytes[41];
  memset(garbageBytes, 'g', 40);
  MS_ASSERT_TRUE(msStringNew(&L->heap, garbageBytes, 40) != NULL);
  struct MsGcStats before;
  msGcGetStats(L, &before);
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  struct MsGcStats after;
  msGcGetStats(L, &after);
  MS_ASSERT_EQ(before.objectCount - 3, after.objectCount);
  MS_ASSERT_EQ(before.collectCount + 1, after.collectCount);
  MS_ASSERT_EQ(0, after.allocBytes);
  MS_ASSERT_EQ(6000, msIntWordValue(globalValue));
  MS_ASSERT_EQ(6001, msIntWordValue(stackValue));
  MS_ASSERT_EQ(6002, msIntWordValue(explicitValue));
  MS_ASSERT_EQ(6003, msIntWordValue(cachedMethod));
  MS_ASSERT_TRUE(L->error == error);
  MS_ASSERT_TRUE(msStringFromCStr(&L->heap, "gc_interned_root") == interned);
  MS_ASSERT_TRUE(msStateGetGlobal(L, globalName) == globalValue);
  size_t liveBytes = 0;
  for (struct MsObject* obj = L->gc.allObjects; obj != NULL; obj = obj->header.gcNext) {
    MS_ASSERT_EQ(MS_GC_WHITE, obj->header.markColor);
    liveBytes += msObjSize(obj);
  }
  MS_ASSERT_EQ(liveBytes, after.lastLiveBytes);
  MS_ASSERT_TRUE(after.thresholdBytes == MS_GC_MIN_THRESHOLD_BYTES
      || after.thresholdBytes == after.lastLiveBytes * 2);
  msCloseState(L);
  struct MsMemStats memory;
  msMemGetStats(&memory);
  MS_ASSERT_EQ(0, memory.liveBlocks);
}

MS_TEST(gc, preservesCallFrameProtoUpvalueAndScratchRoots) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  char bytes[41];
  memset(bytes, 'p', 40);
  struct MsObject* constant = (struct MsObject*)msStringNew(&L->heap, bytes, 40);
  struct MsObject* upvalueValue = msNewInt(L, 8000);
  struct MsObject* scratchValue = msNewInt(L, 8001);
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->consts = msAlloc(sizeof(*proto->consts));
  proto->consts[0] = constant;
  proto->constsLen = 1;
  struct MsUpvalue upvalue = {.closed = upvalueValue, .location = &upvalue.closed};
  struct MsUpvalue* upvalues[] = {&upvalue};
  L->main.frames = msAlloc(sizeof(*L->main.frames));
  memset(L->main.frames, 0, sizeof(*L->main.frames));
  L->main.framesCap = 1;
  L->main.frameCount = 1;
  L->main.frames[0].proto = proto;
  L->main.frames[0].upvalues = upvalues;
  L->main.frames[0].upvalueCount = 1;
  L->main.scratch = msAlloc(sizeof(*L->main.scratch));
  L->main.scratch[0] = scratchValue;
  L->main.scratchLen = 1;
  L->main.scratchCap = 1;
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(constant));
  MS_ASSERT_EQ(8000, msIntWordValue(upvalueValue));
  MS_ASSERT_EQ(8001, msIntWordValue(scratchValue));
  L->main.frameCount = 0;
  L->main.frames[0].upvalues = NULL;
  msFree(L->main.frames);
  L->main.frames = NULL;
  L->main.framesCap = 0;
  msProtoFree(proto);
  L->main.scratchLen = 0;
  msCloseState(L);
}

MS_TEST(gc, activeFrameKeepsFunctionOwnerAlive) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->upvalueCount = 1;
  struct MsObject* function = msNewFunction(L, proto);
  struct MsUpvalue* upvalue = msAlloc(sizeof(*upvalue));
  memset(upvalue, 0, sizeof(*upvalue));
  upvalue->closed = msNewInt(L, 8100);
  upvalue->location = &upvalue->closed;
  upvalue->refcount = 1;
  struct MsUpvalue** upvalues = msAlloc(sizeof(*upvalues));
  upvalues[0] = upvalue;
  msFunctionAttachUpvalues((struct MsFunction*)function, upvalues, 1);
  L->main.frames = msAlloc(sizeof(*L->main.frames));
  memset(L->main.frames, 0, sizeof(*L->main.frames));
  L->main.framesCap = 1;
  L->main.frameCount = 1;
  L->main.frames[0].function = (struct MsFunction*)function;
  L->main.frames[0].proto = proto;
  L->main.frames[0].upvalues = upvalues;
  L->main.frames[0].upvalueCount = 1;
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  bool found = false;
  for (struct MsObject* obj = L->gc.allObjects; obj != NULL; obj = obj->header.gcNext) {
    if (obj == function) {
      found = true;
    }
  }
  MS_ASSERT_TRUE(found);
  MS_ASSERT_EQ(8100, msIntWordValue(upvalue->closed));
  L->main.frameCount = 0;
  L->main.frames[0].upvalues = NULL;
  msFree(L->main.frames);
  L->main.frames = NULL;
  L->main.framesCap = 0;
  msProtoFree(proto);
  msCloseState(L);
}

MS_TEST(gc, unreachableClosureKeepsOpenUpvalueUntilClose) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  L->main.stack = msAlloc(sizeof(*L->main.stack));
  L->main.stackCap = 1;
  L->main.stackTop = 1;
  L->main.stack[0] = msNewInt(L, 8200);
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->upvalueCount = 1;
  struct MsObject* function = msNewFunction(L, proto);
  struct MsUpvalue** upvalues = msAlloc(sizeof(*upvalues));
  upvalues[0] = msUpvalueCapture(L, &L->main, &L->main.stack[0]);
  msFunctionAttachUpvalues((struct MsFunction*)function, upvalues, 1);
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_TRUE(L->main.openUpvalues != NULL);
  MS_ASSERT_EQ(8200, msIntWordValue(*L->main.openUpvalues->location));
  msUpvalueClose(&L->main, L->main.stack);
  MS_ASSERT_TRUE(L->main.openUpvalues == NULL);
  L->main.stackTop = 0;
  msProtoFree(proto);
  msCloseState(L);
}

MS_TEST(gc, vmRootWrappersUseExplicitRootStack) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* value = msNewInt(L, 7000);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, NULL));
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, value));
  MS_ASSERT_EQ(0, L->main.stackTop);
  MS_ASSERT_EQ(2, L->gc.rootCount);
  MS_ASSERT_TRUE(L->gc.roots[0] == NULL);
  MS_ASSERT_TRUE(L->gc.roots[1] == value);
  msVmRootPop(L);
  msVmRootPop(L);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msCloseState(L);
}

MS_TEST(gc, automaticTriggerAndNestedDisable) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsGcStats before;
  msGcGetStats(L, &before);
  L->gc.thresholdBytes = L->gc.allocBytes;
  msGcDisable(L);
  msGcDisable(L);
  MS_ASSERT_TRUE(msNewInt(L, 9000) != NULL);
  MS_ASSERT_EQ(before.collectCount, L->gc.collectCount);
  msGcEnable(L);
  MS_ASSERT_EQ(before.collectCount, L->gc.collectCount);
  msGcEnable(L);
  MS_ASSERT_EQ(before.collectCount + 1, L->gc.collectCount);
  msGcDisable(L);
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_EQ(before.collectCount + 2, L->gc.collectCount);
  msGcEnable(L);
  MS_ASSERT_EQ(before.collectCount + 2, L->gc.collectCount);
  msCloseState(L);
}

MS_TEST(gc, rootGrowthOomRestoresState) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* value = msNewInt(L, 9100);
  msMemSetFailAfter(0);
  MsResult result = msGcRootPush(L, value);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, result);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_EQ(0, L->gc.rootCapacity);
  MS_ASSERT_TRUE(L->gc.roots == NULL);
  msStateClearError(L);
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, value));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_EQ(9100, msIntWordValue(value));
  msGcRootPop(L);
  msCloseState(L);
}

MS_TEST(gc, markingOomDoesNotSweepAndCanRetry) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* list = msNewList(L, 0);
  struct MsObject* child = msNewInt(L, 9200);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, child));
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, list));
  struct MsGcStats before;
  msGcGetStats(L, &before);
  msMemSetFailAfter(0);
  MsResult result = msGcCollect(L);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, result);
  MS_ASSERT_EQ(before.objectCount, L->gc.objectCount);
  MS_ASSERT_EQ(before.collectCount, L->gc.collectCount);
  msStateClearError(L);
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_EQ(before.collectCount + 1, L->gc.collectCount);
  MS_ASSERT_EQ(9200, msIntWordValue(child));
  msGcRootPop(L);
  msCloseState(L);
}

MS_TEST(gc, containerGrowthAccountsAuxiliaryBytes) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* list = msNewList(L, 0);
  size_t beforeList = L->gc.allocBytes;
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, msNewInt(L, 1)));
  MS_ASSERT_EQ(beforeList + 4 * sizeof(struct MsObject*), L->gc.allocBytes);
  struct MsObject* dict = msNewDict(L);
  size_t beforeDict = L->gc.allocBytes;
  struct MsObject* key = (struct MsObject*)msStringFromCStr(&L->heap, "accounted");
  size_t beforeInsert = L->gc.allocBytes;
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, (struct MsDict*)dict, key, msNewInt(L, 2)));
  MS_ASSERT_EQ(beforeInsert + 8 * (sizeof(struct MsDictEntry) + sizeof(int32_t)), L->gc.allocBytes);
  MS_ASSERT_EQ(0, L->gc.collectCount);
  MS_ASSERT_TRUE(beforeDict >= beforeList);
  msCloseState(L);
}

MS_TEST(gc, compilationProtectsConstantsUnderPressure) {
  const char* path = "gc_compile_test.ms";
  FILE* file = fopen(path, "wb");
  MS_ASSERT_TRUE(file != NULL);
  if (file == NULL) {
    return;
  }
  char first[241];
  char last[241];
  for (int i = 0; i < 6000; ++i) {
    char text[241];
    memset(text, 'a' + i % 26, 240);
    text[240] = '\0';
    snprintf(text + 220, 21, "%d", i);
    fprintf(file, "v%d := \"%s\"\n", i, text);
    if (i == 0) {
      memcpy(first, text, sizeof(first));
    }
    if (i == 5999) {
      memcpy(last, text, sizeof(last));
    }
  }
  fprintf(file, "assert(v0 == \"%s\")\n", first);
  fprintf(file, "assert(v5999 == \"%s\")\n", last);
  fclose(file);
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    remove(path);
    return;
  }
  L->gc.thresholdBytes = 0;
  MsResult result = msEvalFile(L, path);
  remove(path);
  MS_ASSERT_EQ(MS_OK, result);
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
  {"gc.initAndRegisterObjects", testgcinitAndRegisterObjects},
  {"gc.marksNestedGraphWithBudget", testgcmarksNestedGraphWithBudget},
  {"gc.cyclicGraphMarkingTerminates", testgccyclicGraphMarkingTerminates},
  {"gc.collectsOnlyUnreachableObjects", testgccollectsOnlyUnreachableObjects},
  {"gc.preservesCallFrameProtoUpvalueAndScratchRoots", testgcpreservesCallFrameProtoUpvalueAndScratchRoots},
  {"gc.activeFrameKeepsFunctionOwnerAlive", testgcactiveFrameKeepsFunctionOwnerAlive},
  {"gc.unreachableClosureKeepsOpenUpvalueUntilClose", testgcunreachableClosureKeepsOpenUpvalueUntilClose},
  {"gc.vmRootWrappersUseExplicitRootStack", testgcvmRootWrappersUseExplicitRootStack},
  {"gc.automaticTriggerAndNestedDisable", testgcautomaticTriggerAndNestedDisable},
  {"gc.rootGrowthOomRestoresState", testgcrootGrowthOomRestoresState},
  {"gc.markingOomDoesNotSweepAndCanRetry", testgcmarkingOomDoesNotSweepAndCanRetry},
  {"gc.containerGrowthAccountsAuxiliaryBytes", testgccontainerGrowthAccountsAuxiliaryBytes},
  {"gc.compilationProtectsConstantsUnderPressure", testgccompilationProtectsConstantsUnderPressure},
};

MS_TEST_MAIN(msTestCases)
