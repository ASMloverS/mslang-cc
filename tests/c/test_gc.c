#include <stdio.h>
#include <string.h>

#include <mslang/container.h>
#include <mslang/gc.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "ms_test.h"
#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

MS_API const char* msAsCString(MsState* L, MsObject* obj);

static struct MsObject* msTestGcCFunction(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_UNUSED(argc);
  MS_UNUSED(argv);
  return msNewNil(L);
}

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

MS_TEST(gc, stateConfigurationThresholds) {
  MsConfig positive = {.gcThresholdBytes = 4096};
  MsState* L = msNewStateWithConfig(&positive);
  MS_ASSERT_TRUE(L != NULL);
  struct MsGcStats stats;
  msGcGetStats(L, &stats);
  MS_ASSERT_EQ(4096, stats.thresholdBytes);
  msCloseState(L);

  MsConfig zero = {.gcThresholdBytes = 0};
  L = msNewStateWithConfig(&zero);
  MS_ASSERT_TRUE(L != NULL);
  msGcGetStats(L, &stats);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, stats.thresholdBytes);
  msCloseState(L);

  MsConfig negative = {.gcThresholdBytes = -1};
  L = msNewStateWithConfig(&negative);
  MS_ASSERT_TRUE(L != NULL);
  msGcGetStats(L, &stats);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, stats.thresholdBytes);
  msCloseState(L);

  L = msNewStateWithConfig(NULL);
  MS_ASSERT_TRUE(L != NULL);
  msGcGetStats(L, &stats);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, stats.thresholdBytes);
  msCloseState(L);
}

MS_TEST(gc, publicErrorOomAndNonStringMessage) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  msMemSetFailAfter(0);
  msRaiseTypeError(L, "allocation %s", "failure");
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));

  struct MsObject* error = msNewInt(L, 5000);
  MS_ASSERT_TRUE(error != NULL);
  msRaise(L, error);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
  msGCCollect(L);
  MS_ASSERT_TRUE(msErrorGet(L) == error);
  MS_ASSERT_TRUE(!msErrorOccurred(L));

  msRaiseRuntimeError(L, "clear me");
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
  msCloseState(L);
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

MS_TEST(gc, protoMarkingIsIdempotentPerCollection) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->refcount = 1;
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, (struct MsObject*)proto));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, (struct MsObject*)proto));
  MS_ASSERT_EQ(1, L->gc.markStackCount);
  bool done = false;
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(done);
  msProtoFree(proto);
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
  struct MsObject* error = L->error;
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
    liveBytes += msObjSize(L, obj);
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
  proto->refcount = 1;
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
  proto->refcount = 1;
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
  proto->refcount = 1;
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

MS_TEST(gc, preservesCompositeContainerAndCallableGraph) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  char constantBytes[41];
  memset(constantBytes, 'c', 40);
  constantBytes[40] = '\0';
  struct MsObject* constant = (struct MsObject*)msStringNew(&L->heap, constantBytes, 40);
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->refcount = 1;
  proto->consts = msAlloc(sizeof(*proto->consts));
  proto->consts[0] = constant;
  proto->constsLen = 1;
  proto->defaultCount = 1;
  struct MsObject* function = msNewFunction(L, proto);
  struct MsObject** defaults = msAlloc(sizeof(*defaults));
  defaults[0] = msNewInt(L, 8400);
  msFunctionAttachDefaults((struct MsFunction*)function, defaults, 1);
  char callableBytes[41];
  memset(callableBytes, 'f', 40);
  callableBytes[40] = '\0';
  struct MsString* callableName = msStringNew(&L->heap, callableBytes, 40);
  struct MsObject* cFunction = msNewCFunction(L, callableName, msTestGcCFunction);
  struct MsObject* klass = msNewClass(L, msStringFromCStr(&L->heap, "GcGraph"));
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(L, (struct MsClass*)klass,
      msStringFromCStr(&L->heap, "keep"), function));
  MS_ASSERT_EQ(MS_OK, msClassAddStatic(L, (struct MsClass*)klass,
      msStringFromCStr(&L->heap, "callback"), cFunction));
  struct MsObject* instance = msNewInstance(L, (struct MsClass*)klass);
  struct MsObject* dict = msNewDict(L);
  struct MsObject* list = msNewList(L, 0);
  struct MsObject* key = (struct MsObject*)msStringFromCStr(&L->heap, "items");
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, (struct MsDict*)dict, key, list));
  struct MsObject* deletedKey = (struct MsObject*)msStringFromCStr(&L->heap, "deleted");
  struct MsObject* deletedValue = msNewInt(L, 8401);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, (struct MsDict*)dict, deletedKey, deletedValue));
  MS_ASSERT_EQ(MS_OK, msDictDeleteKey(L, (struct MsDict*)dict, deletedKey));
  MS_ASSERT_EQ(MS_OK, msObjSetAttr(L, instance, msStringFromCStr(&L->heap, "storage"), dict));
  struct MsObject* bound = msNewBoundMethod(L, instance, function);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, bound));
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, instance));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  bool deletedSurvived = false;
  for (struct MsObject* obj = L->gc.allObjects; obj != NULL; obj = obj->header.gcNext) {
    deletedSurvived = deletedSurvived || obj == deletedValue;
  }
  MS_ASSERT_TRUE(!deletedSurvived);
  MS_ASSERT_EQ(8400, msIntWordValue(((struct MsFunction*)function)->defaults[0]));
  MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(constant));
  MS_ASSERT_TRUE(strcmp(msStringData(callableName), callableBytes) == 0);
  MS_ASSERT_TRUE(msClassFindMethod((struct MsClass*)klass,
      msStringFromCStr(&L->heap, "keep")) == function);
  MS_ASSERT_TRUE(msDictGetValue(L, (struct MsDict*)dict, key) == list);
  MS_ASSERT_TRUE(((struct MsBoundMethod*)bound)->receiver == instance);
  msGcRootPop(L);
  msProtoFree(proto);
  msCloseState(L);
}

MS_TEST(gc, externalCallArgsSurviveBindingCollection) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->refcount = 1;
  proto->localCount = 1;
  proto->stackSize = 1;
  proto->hasVarArgs = true;
  struct MsObject* argv[] = {msNewInt(L, 8300), msNewInt(L, 8301)};
  L->gc.thresholdBytes = L->gc.allocBytes;
  MS_ASSERT_EQ(MS_OK, msVmPushFrame(L, &L->main, proto, 2, argv));
  bool foundFirst = false;
  bool foundSecond = false;
  for (struct MsObject* obj = L->gc.allObjects; obj != NULL; obj = obj->header.gcNext) {
    foundFirst = foundFirst || obj == argv[0];
    foundSecond = foundSecond || obj == argv[1];
  }
  MS_ASSERT_TRUE(foundFirst);
  MS_ASSERT_TRUE(foundSecond);
  if (foundFirst && foundSecond) {
    struct MsList* packed = (struct MsList*)L->main.stack[1];
    MS_ASSERT_TRUE(packed->items[0] == argv[0]);
    MS_ASSERT_TRUE(packed->items[1] == argv[1]);
    MS_ASSERT_EQ(8300, msIntWordValue(packed->items[0]));
    MS_ASSERT_EQ(8301, msIntWordValue(packed->items[1]));
  }
  L->main.frameCount = 0;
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
#ifdef NDEBUG
  msVmRootPop(L);
  MS_ASSERT_EQ(0, L->gc.rootCount);
#endif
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

MS_TEST(gc, publicGcWrappersControlCollection) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  struct MsGcStats before;
  msGcGetStats(L, &before);
  L->gc.thresholdBytes = L->gc.allocBytes;
  msGCDisable(L);
  msGCDisable(L);
  MS_ASSERT_TRUE(msNewInt(L, 9000) != NULL);
  MS_ASSERT_EQ(before.collectCount, L->gc.collectCount);
  msGCEnable(L);
  MS_ASSERT_EQ(before.collectCount, L->gc.collectCount);
  msGCEnable(L);
  MS_ASSERT_EQ(before.collectCount + 1, L->gc.collectCount);
  msGCDisable(L);
  msGCCollect(L);
  MS_ASSERT_EQ(before.collectCount + 2, L->gc.collectCount);
  msGCEnable(L);
  MS_ASSERT_EQ(before.collectCount + 2, L->gc.collectCount);
  msCloseState(L);
}

MS_TEST(gc, publicRootPushOomRestoresState) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  struct MsObject* value = msNewInt(L, 9100);
  msMemSetFailAfter(0);
  msRootPush(L, value);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_EQ(0, L->gc.rootCapacity);
  MS_ASSERT_TRUE(L->gc.roots == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  msRootPush(L, value);
  MS_ASSERT_EQ(1, L->gc.rootCount);
  msGCCollect(L);
  MS_ASSERT_EQ(9100, msIntWordValue(value));
  msRootPop(L);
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

MS_TEST(gc, concatRootPushOomRestoresExactDepth) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  char firstBytes[41];
  char secondBytes[41];
  memset(firstBytes, 'a', 40);
  memset(secondBytes, 'b', 40);
  firstBytes[40] = '\0';
  secondBytes[40] = '\0';
  struct MsObject* first = (struct MsObject*)msStringNew(&L->heap, firstBytes, 40);
  struct MsObject* second = (struct MsObject*)msStringNew(&L->heap, secondBytes, 40);
  MS_ASSERT_TRUE(first != NULL && second != NULL);

  size_t rootDepth = L->gc.rootCount;
  msMemSetFailAfter(0);
  struct MsObject* result = msStrConcat(L, first, second);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(result == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  msStateClearError(L);

  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, NULL));
  while (L->gc.rootCount < L->gc.rootCapacity) {
    MS_ASSERT_EQ(MS_OK, msGcRootPush(L, NULL));
  }
  msGcRootPop(L);
  rootDepth = L->gc.rootCount;
  msMemSetFailAfter(0);
  result = msStrConcat(L, first, second);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(result == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  msStateClearError(L);
  while (L->gc.rootCount > 0) {
    msGcRootPop(L);
  }
  msCloseState(L);
}

MS_TEST(gc, concatAutomaticCollectionPreservesOperands) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  char firstBytes[41];
  char secondBytes[41];
  memset(firstBytes, 'a', 40);
  memset(secondBytes, 'b', 40);
  firstBytes[40] = '\0';
  secondBytes[40] = '\0';
  struct MsObject* first = (struct MsObject*)msStringNew(&L->heap, firstBytes, 40);
  struct MsObject* second = (struct MsObject*)msStringNew(&L->heap, secondBytes, 40);
  MS_ASSERT_TRUE(first != NULL && second != NULL);
  uint64_t collectCount = L->gc.collectCount;
  L->gc.thresholdBytes = 0;
  struct MsObject* result = msStrConcat(L, first, second);
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(collectCount + 1, L->gc.collectCount);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(result));
  MS_ASSERT_EQ(80, msStringByteLen((struct MsString*)result));
  MS_ASSERT_TRUE(memcmp(msStringData((struct MsString*)result), firstBytes, 40) == 0);
  MS_ASSERT_TRUE(memcmp(msStringData((struct MsString*)result) + 40, secondBytes, 40) == 0);
  msCloseState(L);
}

MS_TEST(gc, publicConstructorOomPaths) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  msMemSetFailAfter(0);
  MS_ASSERT_TRUE(msNewInt(L, 5000) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  msMemSetFailAfter(0);
  MS_ASSERT_TRUE(msNewFloat(L, 1.5) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  msStateClearError(L);

  char longString[41];
  memset(longString, 's', 40);
  longString[40] = '\0';
  msMemSetFailAfter(0);
  MS_ASSERT_TRUE(msNewStringN(L, longString, 40) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(L->error == NULL);
  msStateClearError(L);

  msMemSetFailAfter(0);
  MS_ASSERT_TRUE(msNewList(L, 0) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  msStateClearError(L);

  msMemSetFailAfter(0);
  MS_ASSERT_TRUE(msNewDict(L) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  msStateClearError(L);

  msMemSetFailAfter(1);
  MS_ASSERT_TRUE(msNewList(L, 1) == NULL);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  msStateClearError(L);
  msCloseState(L);
  struct MsMemStats memory;
  msMemGetStats(&memory);
  MS_ASSERT_EQ(0, memory.liveBlocks);
}

MS_TEST(gc, markingOomDoesNotSweepAndCanRetry) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* list = msNewList(L, 0);
  struct MsObject* child = NULL;
  for (int i = 0; i < 400; ++i) {
    child = msNewInt(L, 9200 + i);
    MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, child));
  }
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, list));
  L->gc.markStack = msRealloc(L->gc.markStack, 256 * sizeof(*L->gc.markStack));
  MS_ASSERT_TRUE(L->gc.markStack != NULL);
  L->gc.markStackCapacity = 256;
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
  MS_ASSERT_EQ(9599, msIntWordValue(child));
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

MS_TEST(gc, functionsSurviveAcrossEvaluations) {
  const char* definePath = "gc_define_function_test.ms";
  const char* callPath = "gc_call_function_test.ms";
  FILE* file = fopen(definePath, "wb");
  MS_ASSERT_TRUE(file != NULL);
  if (file == NULL) {
    return;
  }
  fputs("func keep(value) { return value + 1 }\n", file);
  fclose(file);
  FILE* callFile = fopen(callPath, "wb");
  MS_ASSERT_TRUE(callFile != NULL);
  if (callFile == NULL) {
    remove(definePath);
    return;
  }
  fputs("assert(keep(41) == 42)\n", callFile);
  fclose(callFile);
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    remove(definePath);
    remove(callPath);
    return;
  }
  MS_ASSERT_EQ(MS_OK, msEvalFile(L, definePath));
  char bytes[41];
  memset(bytes, 'r', 40);
  for (int i = 0; i < 512; ++i) {
    MS_ASSERT_TRUE(msStringNew(&L->heap, bytes, 40) != NULL);
  }
  L->gc.thresholdBytes = 0;
  MsResult result = msEvalFile(L, callPath);
  remove(definePath);
  remove(callPath);
  MS_ASSERT_EQ(MS_OK, result);
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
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

MS_TEST(gc, exceptionCyclesAndTracebackAreTraversed) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsClass* type = msExceptionTypeOf(L, MS_EXC_RUNTIME_ERROR);
  struct MsObject* firstObject = msExceptionNew(L, type, msHeapNil(&L->heap));
  struct MsObject* secondObject = msExceptionNew(L, type, msHeapNil(&L->heap));
  MS_ASSERT_TRUE(firstObject != NULL && secondObject != NULL);
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, firstObject));
  struct MsException* first = (struct MsException*)firstObject;
  struct MsException* second = (struct MsException*)secondObject;
  first->context = secondObject;
  second->context = firstObject;
  second->message = (struct MsObject*)msStringFromCStr(&L->heap, "kept");
  first->traceback = msNewList(L, 1);
  MS_ASSERT_TRUE(second->message != NULL && first->traceback != NULL);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)first->traceback, secondObject));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_TRUE(msExceptionFromObject(L, first->context) == second);
  MS_ASSERT_TRUE(msExceptionFromObject(L, second->context) == first);
  MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(second->message));
  MS_ASSERT_EQ(1, msListLen((struct MsList*)first->traceback));
  struct MsGcStats before;
  msGcGetStats(L, &before);
  msGcRootPop(L);
  first = NULL;
  second = NULL;
  firstObject = NULL;
  secondObject = NULL;
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  struct MsGcStats after;
  msGcGetStats(L, &after);
  MS_ASSERT_TRUE(after.objectCount < before.objectCount);
  msCloseState(L);
}

MS_TEST(gc, errorGetFormattingRootsException) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "raise ValueError(\"rooted\")\n", "rooted.ms"));
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  L->gc.thresholdBytes = 0;
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL);
  if (message != NULL) {
    MS_ASSERT_EQ(0, strcmp(message, "ValueError: rooted"));
  }
  msCloseState(L);
}

static struct MsObject* msTestGcDouble(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 1 || msObjectTag(argv[0]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "expected one int");
    return NULL;
  }
  return msNewInt(L, msIntWordValue(argv[0]) * 2);
}

MS_TEST(gc, nativeIteratorGraphSurvivesCollection) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* list = msNewList(L, 1);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, msNewInt(L, 21)));
  struct MsObject* inner = msIterNew(L, MS_ITER_LIST, list);
  struct MsObject* iterator = msIterNew(L, MS_ITER_MAP, inner);
  struct MsObject* callable = msNewCFunction(L, msStringFromCStr(&L->heap, "double"), msTestGcDouble);
  ((struct MsIterator*)iterator)->aux = callable;
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, iterator));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_TRUE(((struct MsIterator*)iterator)->source == inner);
  MS_ASSERT_TRUE(((struct MsIterator*)iterator)->aux == callable);
  struct MsObject* value = NULL;
  bool hasValue = false;
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(hasValue && msIntWordValue(value) == 42);
  MS_ASSERT_EQ(1, L->gc.rootCount);
  msGcRootPop(L);
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
  {"gc.initAndRegisterObjects", testgcinitAndRegisterObjects},
  {"gc.stateConfigurationThresholds", testgcstateConfigurationThresholds},
  {"gc.publicErrorOomAndNonStringMessage", testgcpublicErrorOomAndNonStringMessage},
  {"gc.marksNestedGraphWithBudget", testgcmarksNestedGraphWithBudget},
  {"gc.protoMarkingIsIdempotentPerCollection", testgcprotoMarkingIsIdempotentPerCollection},
  {"gc.cyclicGraphMarkingTerminates", testgccyclicGraphMarkingTerminates},
  {"gc.collectsOnlyUnreachableObjects", testgccollectsOnlyUnreachableObjects},
  {"gc.preservesCallFrameProtoUpvalueAndScratchRoots", testgcpreservesCallFrameProtoUpvalueAndScratchRoots},
  {"gc.activeFrameKeepsFunctionOwnerAlive", testgcactiveFrameKeepsFunctionOwnerAlive},
  {"gc.unreachableClosureKeepsOpenUpvalueUntilClose", testgcunreachableClosureKeepsOpenUpvalueUntilClose},
  {"gc.preservesCompositeContainerAndCallableGraph", testgcpreservesCompositeContainerAndCallableGraph},
  {"gc.externalCallArgsSurviveBindingCollection", testgcexternalCallArgsSurviveBindingCollection},
  {"gc.vmRootWrappersUseExplicitRootStack", testgcvmRootWrappersUseExplicitRootStack},
  {"gc.automaticTriggerAndNestedDisable", testgcautomaticTriggerAndNestedDisable},
  {"gc.publicGcWrappersControlCollection", testgcpublicGcWrappersControlCollection},
  {"gc.publicRootPushOomRestoresState", testgcpublicRootPushOomRestoresState},
  {"gc.rootGrowthOomRestoresState", testgcrootGrowthOomRestoresState},
  {"gc.concatRootPushOomRestoresExactDepth", testgcconcatRootPushOomRestoresExactDepth},
  {"gc.concatAutomaticCollectionPreservesOperands", testgcconcatAutomaticCollectionPreservesOperands},
  {"gc.publicConstructorOomPaths", testgcpublicConstructorOomPaths},
  {"gc.markingOomDoesNotSweepAndCanRetry", testgcmarkingOomDoesNotSweepAndCanRetry},
  {"gc.containerGrowthAccountsAuxiliaryBytes", testgccontainerGrowthAccountsAuxiliaryBytes},
  {"gc.functionsSurviveAcrossEvaluations", testgcfunctionsSurviveAcrossEvaluations},
  {"gc.compilationProtectsConstantsUnderPressure", testgccompilationProtectsConstantsUnderPressure},
  {"gc.exceptionCyclesAndTracebackAreTraversed", testgcexceptionCyclesAndTracebackAreTraversed},
  {"gc.errorGetFormattingRootsException", testgcerrorGetFormattingRootsException},
  {"gc.nativeIteratorGraphSurvivesCollection", testgcnativeIteratorGraphSurvivesCollection},
};

MS_TEST_MAIN(msTestCases)
