#include <limits.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <mslang/call.h>
#include <mslang/gc.h>

#include "core/ms_memory.h"
#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_operator.h"
#include "object/ms_slice.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_opcode.h"
#include "vm/ms_proto.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"
#include "ms_test.h"

static void msVmTestCloseState(MsState* L) {
  msMemSetFailAfter(-1);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static struct MsObject* msVmTestCAddOne(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 1 || msObjectTag(argv[0]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "expected one int");
    return NULL;
  }
  return msNewInt(L, msIntWordValue(argv[0]) + 1);
}

static struct MsObject* msVmTestCRaiseInt(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_UNUSED(argc);
  MS_UNUSED(argv);
  msRaise(L, msNewInt(L, 42));
  return NULL;
}

static struct MsProto* msVmTestRawProto(void) {
  struct MsProtoBuilder builder;
  msProtoBuilderInit(&builder);
  MS_ASSERT_EQ(0, msProtoEmitABC(&builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&builder, MS_OP_RETURN, 0, 0));
  builder.proto.stackSize = 1;
  struct MsProto* proto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&builder, &proto));
  return proto;
}

MS_TEST(vm, stateLifecycleGlobalsAndErrors) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }

  int initialGlobals = L->globalsLen;
  int expectedGlobalsCap = L->globalsCap;
  MS_ASSERT_TRUE(msNewNil(L) == msNewNil(L));
  MS_ASSERT_TRUE(msNewBool(L, true) == msNewBool(L, true));
  MS_ASSERT_TRUE(msNewBool(L, false) != msNewBool(L, true));
  struct MsObject* answer = msNewInt(L, 42);
  struct MsObject* ratio = msNewFloat(L, 2.5);
  MS_ASSERT_EQ(42, msIntWordValue(answer));
  MS_ASSERT_TRUE(msFloatValue(ratio) == 2.5);

  struct MsString* name = msStringFromCStr(&L->heap,
      "a-global-name-longer-than-thirty-two-bytes");
  MS_ASSERT_TRUE(name != NULL);
  MS_ASSERT_EQ(MS_OK, msStateSetGlobal(L, name, answer));
  MS_ASSERT_TRUE(msStateGetGlobal(L, name) == answer);
  MS_ASSERT_TRUE(msStateGetGlobal(L, msStringFromCStr(&L->heap, "missing")) == NULL);

  char nameBuffer[32];
  for (int i = 0; i < 9; ++i) {
    snprintf(nameBuffer, sizeof(nameBuffer), "global_%d", i);
    struct MsString* globalName = msStringFromCStr(&L->heap, nameBuffer);
    MS_ASSERT_TRUE(globalName != NULL);
    MS_ASSERT_EQ(MS_OK, msStateSetGlobal(L, globalName, answer));
  }
  MS_ASSERT_EQ(initialGlobals + 10, L->globalsLen);
  while (expectedGlobalsCap < L->globalsLen) {
    expectedGlobalsCap *= 2;
  }
  MS_ASSERT_EQ(expectedGlobalsCap, L->globalsCap);
  MS_ASSERT_TRUE(msStateGetGlobal(L, name) == answer);
  MS_ASSERT_TRUE(msStateGetGlobal(L, msStringFromCStr(&L->heap, "global_0")) == answer);
  MS_ASSERT_EQ(MS_OK, msStateSetGlobal(L, name, ratio));
  MS_ASSERT_EQ(initialGlobals + 10, L->globalsLen);
  MS_ASSERT_TRUE(msStateGetGlobal(L, name) == ratio);

  msRaiseTypeError(L, "bad %s", "value");
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "TypeError: bad value") != NULL);
  msStateClearError(L);
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);

  msRaiseRuntimeError(L, "");
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), ""));
  msRaiseRuntimeError(L, "first %s", "message");
  msRaiseRuntimeError(L, "latest %s", "message");
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), "latest message"));

  msVmTestCloseState(L);
}

MS_TEST(vm, stateSizeAdditionChecksOverflow) {
  size_t result = 17;
  MS_ASSERT_TRUE(msStateAddSize(2, 3, &result));
  MS_ASSERT_EQ(5, result);
  MS_ASSERT_TRUE(msStateAddSize(SIZE_MAX, 0, &result));
  MS_ASSERT_TRUE(result == SIZE_MAX);
  MS_ASSERT_TRUE(msStateAddSize(SIZE_MAX - 1, 1, &result));
  MS_ASSERT_TRUE(result == SIZE_MAX);

  result = 17;
  MS_ASSERT_TRUE(!msStateAddSize(SIZE_MAX, 1, &result));
  MS_ASSERT_EQ(17, result);
  MS_ASSERT_TRUE(!msStateAddSize(SIZE_MAX - 1, 2, &result));
  MS_ASSERT_EQ(17, result);
}

MS_TEST(vm, functionObjects) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto* proto = msVmTestRawProto();
  MS_ASSERT_TRUE(proto != NULL);

  struct MsObject* function = msNewFunction(L, proto);
  MS_ASSERT_TRUE(function != NULL);
  MS_ASSERT_EQ(MS_TYPE_FUNCTION, msObjectTag(function));
  MS_ASSERT_TRUE(msFunctionProto(function) == proto);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->upvalues == NULL);
  MS_ASSERT_EQ(0, ((struct MsFunction*)function)->upvalueCount);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->defaults == NULL);
  MS_ASSERT_EQ(0, ((struct MsFunction*)function)->defaultsLen);
  MS_ASSERT_TRUE(msAsCFunction(function) == NULL);
  MS_ASSERT_TRUE(msFunctionIsCallable(function));
  MS_ASSERT_TRUE(!msFunctionIsCallable(NULL));

  struct MsString* name = msStringFromCStr(&L->heap, "addOne");
  struct MsObject* cFunction = msNewCFunction(L, name, msVmTestCAddOne);
  MS_ASSERT_TRUE(cFunction != NULL);
  MS_ASSERT_EQ(MS_TYPE_C_FUNCTION, msObjectTag(cFunction));
  MS_ASSERT_TRUE(msAsCFunction(cFunction) == msVmTestCAddOne);
  MS_ASSERT_TRUE(msFunctionProto(cFunction) == NULL);
  MS_ASSERT_TRUE(msFunctionProto(NULL) == NULL);
  MS_ASSERT_TRUE(msAsCFunction(NULL) == NULL);
  MS_ASSERT_TRUE(msFunctionIsCallable(cFunction));
  struct MsObject* args[] = {msNewInt(L, 41)};
  MS_ASSERT_TRUE(!msFunctionIsCallable(args[0]));
  MS_ASSERT_EQ(42, msIntWordValue(msAsCFunction(cFunction)(L, 1, args)));

  struct MsObject** defaults = msAlloc(sizeof(*defaults));
  MS_ASSERT_TRUE(defaults != NULL);
  defaults[0] = args[0];
  proto->defaultCount = 1;
  msFunctionAttachDefaults((struct MsFunction*)function, defaults, 1);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->defaults == defaults);
  MS_ASSERT_EQ(1, ((struct MsFunction*)function)->defaultsLen);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->defaults[0] == args[0]);

  msProtoFree(proto);
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsUsesDefaultsAndReportsPositionals) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsString* names[] = {
    msStringFromCStr(&L->heap, "first"),
    msStringFromCStr(&L->heap, "second"),
    msStringFromCStr(&L->heap, "third")
  };
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "add");
  proto.paramNames = names;
  proto.paramCount = 3;
  proto.localCount = 3;
  proto.defaultCount = 1;
  struct MsObject* sharedDefault = msNewInt(L, 99);
  struct MsObject* defaults[] = {sharedDefault};
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  function.defaults = defaults;
  function.defaultsLen = 1;
  struct MsObject* positional[] = {msNewInt(L, 1), msNewInt(L, 2)};
  struct MsObject* slots[3] = {NULL, NULL, NULL};
  struct MsCallArgs args = {.pos = positional, .posLen = 2};
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] == positional[0]);
  MS_ASSERT_TRUE(slots[1] == positional[1]);
  MS_ASSERT_TRUE(slots[2] == sharedDefault);
  slots[2] = NULL;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[2] == sharedDefault);

  args.posLen = 1;
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L),
      "TypeError: add() missing required positional argument 'second'"));
  msStateClearError(L);
  struct MsObject* tooMany[] = {
    positional[0], positional[1], sharedDefault, msNewInt(L, 4)
  };
  args.pos = tooMany;
  args.posLen = 4;
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L),
      "TypeError: add() takes at most 3 positional argument(s) (4 given)"));
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsBindsKeywordsAndReportsErrors) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsString* names[] = {
    msStringFromCStr(&L->heap, "first"),
    msStringFromCStr(&L->heap, "second"),
    msStringFromCStr(&L->heap, "third")
  };
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "add");
  proto.paramNames = names;
  proto.paramCount = 3;
  proto.localCount = 3;
  proto.defaultCount = 1;
  struct MsObject* defaults[] = {msNewInt(L, 99)};
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  function.defaults = defaults;
  function.defaultsLen = 1;
  struct MsObject* positional[] = {msNewInt(L, 1)};
  struct MsString* kwNames[] = {names[1], names[2]};
  struct MsObject* kwValues[] = {msNewInt(L, 2), msNewInt(L, 3)};
  struct MsObject* slots[3] = {NULL, NULL, NULL};
  struct MsCallArgs args = {
    .pos = positional,
    .posLen = 1,
    .kwNames = kwNames,
    .kwValues = kwValues,
    .kwLen = 2
  };
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] == positional[0]);
  MS_ASSERT_TRUE(slots[1] == kwValues[0]);
  MS_ASSERT_TRUE(slots[2] == kwValues[1]);

  args.kwLen = 1;
  slots[2] = NULL;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[1] == kwValues[0]);
  MS_ASSERT_TRUE(slots[2] == defaults[0]);

  kwNames[0] = names[0];
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L),
      "TypeError: add() got multiple values for argument 'first'"));
  msStateClearError(L);
  struct MsString* unknown = msStringFromCStr(&L->heap, "other");
  kwNames[0] = unknown;
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L),
      "TypeError: add() got an unexpected keyword argument 'other'"));
  msStateClearError(L);
  args.kwNames = NULL;
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), "RuntimeError: invalid function binding arguments"));
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsPacksKeywordDicts) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "collect");
  proto.localCount = 1;
  proto.hasKwArgs = true;
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  struct MsObject* slots[1] = {NULL};
  struct MsCallArgs args = {0};
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] != NULL);
  if (slots[0] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  MS_ASSERT_EQ(MS_TYPE_DICT, msObjectTag(slots[0]));
  MS_ASSERT_EQ(0, msDictLen((struct MsDict*)slots[0]));

  struct MsString* kwNames[] = {
    msStringFromCStr(&L->heap, "alpha"),
    msStringFromCStr(&L->heap, "beta")
  };
  struct MsObject* kwValues[] = {msNewInt(L, 1), msNewInt(L, 2)};
  args.kwNames = kwNames;
  args.kwValues = kwValues;
  args.kwLen = 2;
  slots[0] = NULL;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] != NULL);
  if (slots[0] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  struct MsDict* dict = (struct MsDict*)slots[0];
  MS_ASSERT_EQ(2, msDictLen(dict));
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  for (int i = 0; i < 2; ++i) {
    MS_ASSERT_TRUE(msDictNext(dict, &cursor, &key, &value));
    MS_ASSERT_TRUE(key == (struct MsObject*)kwNames[i]);
    MS_ASSERT_TRUE(value == kwValues[i]);
  }
  MS_ASSERT_TRUE(!msDictNext(dict, &cursor, &key, &value));
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsCombinesDefaultsVarArgsAndKwArgs) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsString* names[] = {
    msStringFromCStr(&L->heap, "first"),
    msStringFromCStr(&L->heap, "second")
  };
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "combined");
  proto.paramNames = names;
  proto.paramCount = 2;
  proto.localCount = 4;
  proto.defaultCount = 1;
  proto.hasVarArgs = true;
  proto.hasKwArgs = true;
  struct MsObject* defaults[] = {msNewInt(L, 2)};
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  function.defaults = defaults;
  function.defaultsLen = 1;
  struct MsObject* positional[] = {
    msNewInt(L, 1), msNewInt(L, 2), msNewInt(L, 3), msNewInt(L, 4)
  };
  struct MsString* kwNames[] = {msStringFromCStr(&L->heap, "enabled")};
  struct MsObject* kwValues[] = {msNewBool(L, true)};
  struct MsObject* slots[4] = {NULL, NULL, NULL, NULL};
  struct MsCallArgs args = {
    .pos = positional,
    .posLen = 1,
    .kwNames = kwNames,
    .kwValues = kwValues,
    .kwLen = 1
  };
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] == positional[0]);
  MS_ASSERT_TRUE(slots[1] == defaults[0]);
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(slots[2]));
  MS_ASSERT_EQ(0, msListLen((struct MsList*)slots[2]));
  MS_ASSERT_EQ(MS_TYPE_DICT, msObjectTag(slots[3]));
  MS_ASSERT_EQ(1, msDictLen((struct MsDict*)slots[3]));

  for (int i = 0; i < 4; ++i) {
    slots[i] = NULL;
  }
  args.posLen = 4;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] == positional[0]);
  MS_ASSERT_TRUE(slots[1] == positional[1]);
  struct MsList* rest = (struct MsList*)slots[2];
  MS_ASSERT_EQ(2, msListLen(rest));
  MS_ASSERT_TRUE(rest->items[0] == positional[2]);
  MS_ASSERT_TRUE(rest->items[1] == positional[3]);
  struct MsDict* options = (struct MsDict*)slots[3];
  MS_ASSERT_EQ(1, msDictLen(options));
  MS_ASSERT_TRUE(options->entries[0].key == (struct MsObject*)kwNames[0]);
  MS_ASSERT_TRUE(options->entries[0].value == kwValues[0]);
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsKwArgAllocationFailuresPropagate) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "collect");
  proto.localCount = 1;
  proto.hasKwArgs = true;
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  struct MsString* kwNames[] = {
    msStringFromCStr(&L->heap, "first"),
    msStringFromCStr(&L->heap, "second")
  };
  struct MsObject* kwValues[] = {msNewInt(L, 1), msNewInt(L, 2)};
  struct MsCallArgs args = {
    .kwNames = kwNames,
    .kwValues = kwValues,
    .kwLen = 2
  };
  for (int64_t failAfter = 0; failAfter <= 3; ++failAfter) {
    struct MsObject* slots[1] = {NULL};
    msMemSetFailAfter(failAfter);
    MsResult result = msFunctionBindArgs(L, &function, &args, slots);
    msMemSetFailAfter(-1);
    if (failAfter < 3) {
      MS_ASSERT_EQ(MS_ERROR_OOM, result);
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
      if (failAfter >= 1) {
        MS_ASSERT_TRUE(slots[0] != NULL);
      }
      if (failAfter == 2 && slots[0] != NULL) {
        struct MsDict* dict = (struct MsDict*)slots[0];
        MS_ASSERT_EQ(0, msDictLen(dict));
        MS_ASSERT_TRUE(dict->entries == NULL);
        MS_ASSERT_TRUE(dict->indices == NULL);
      }
    } else {
      MS_ASSERT_EQ(MS_OK, result);
      MS_ASSERT_TRUE(slots[0] != NULL);
      if (slots[0] != NULL) {
        MS_ASSERT_EQ(2, msDictLen((struct MsDict*)slots[0]));
      }
    }
    msStateClearError(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsPacksFreshVarArgLists) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "collect");
  proto.localCount = 1;
  proto.hasVarArgs = true;
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  struct MsObject* slots[2] = {NULL, NULL};
  struct MsCallArgs args = {0};
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] != NULL);
  if (slots[0] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(slots[0]));
  struct MsObject* firstEmpty = slots[0];
  MS_ASSERT_EQ(0, msListLen((struct MsList*)slots[0]));
  slots[0] = NULL;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] != NULL && slots[0] != firstEmpty);
  if (slots[0] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  MS_ASSERT_EQ(0, msListLen((struct MsList*)slots[0]));

  struct MsObject* positional[] = {msNewInt(L, 10), msNewInt(L, 20), msNewInt(L, 30)};
  args.pos = positional;
  args.posLen = 3;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] != NULL);
  if (slots[0] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  struct MsList* packed = (struct MsList*)slots[0];
  MS_ASSERT_EQ(3, msListLen(packed));
  for (int i = 0; i < 3; ++i) {
    MS_ASSERT_TRUE(packed->items[i] == positional[i]);
  }

  proto.paramCount = 1;
  proto.localCount = 2;
  MS_ASSERT_EQ(MS_OK, msFunctionBindArgs(L, &function, &args, slots));
  MS_ASSERT_TRUE(slots[0] == positional[0]);
  MS_ASSERT_TRUE(slots[1] != NULL);
  if (slots[1] == NULL) {
    msVmTestCloseState(L);
    return;
  }
  packed = (struct MsList*)slots[1];
  MS_ASSERT_EQ(2, msListLen(packed));
  MS_ASSERT_TRUE(packed->items[0] == positional[1]);
  MS_ASSERT_TRUE(packed->items[1] == positional[2]);
  msVmTestCloseState(L);
}

MS_TEST(vm, functionBindArgsVarArgAllocationFailuresPropagate) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto proto;
  memset(&proto, 0, sizeof(proto));
  proto.name = msStringFromCStr(&L->heap, "collect");
  proto.localCount = 1;
  proto.hasVarArgs = true;
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = &proto;
  struct MsObject* positional[] = {msNewInt(L, 10), msNewInt(L, 20)};
  struct MsCallArgs args = {.pos = positional, .posLen = 2};
  for (int64_t failAfter = 0; failAfter <= 2; ++failAfter) {
    struct MsObject* slots[1] = {NULL};
    msMemSetFailAfter(failAfter);
    MsResult result = msFunctionBindArgs(L, &function, &args, slots);
    msMemSetFailAfter(-1);
    if (failAfter < 2) {
      MS_ASSERT_EQ(MS_ERROR_OOM, result);
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
    } else {
      MS_ASSERT_EQ(MS_OK, result);
      MS_ASSERT_TRUE(slots[0] != NULL);
      if (slots[0] != NULL) {
        struct MsList* packed = (struct MsList*)slots[0];
        MS_ASSERT_EQ(2, msListLen(packed));
        MS_ASSERT_TRUE(packed->items[0] == positional[0]);
        MS_ASSERT_TRUE(packed->items[1] == positional[1]);
      }
    }
    msStateClearError(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, slowOperatorSemantics) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* result = msObjectBinaryOp(L, MS_OP_ADD,
      msNewInt(L, INT64_MAX), msNewInt(L, 1));
  MS_ASSERT_TRUE(result == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), "integer overflow"));
  msStateClearError(L);

  result = msObjectBinaryOp(L, MS_OP_ADD,
      (struct MsObject*)msStringFromCStr(&L->heap, "ab"),
      (struct MsObject*)msStringFromCStr(&L->heap, "cd"));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)result), "abcd"));

  struct MsObject* empty = (struct MsObject*)msStringFromCStr(&L->heap, "");
  result = msObjectBinaryOp(L, MS_OP_ADD, empty, empty);
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(0, (long long)msStringByteLen((struct MsString*)result));

  const char nulLhs[] = {'a', '\0', 'b'};
  const char nulRhs[] = {'c', '\0', 'd'};
  const char nulExpected[] = {'a', '\0', 'b', 'c', '\0', 'd'};
  result = msObjectBinaryOp(L, MS_OP_ADD,
      (struct MsObject*)msStringNew(&L->heap, nulLhs, sizeof(nulLhs)),
      (struct MsObject*)msStringNew(&L->heap, nulRhs, sizeof(nulRhs)));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(6, (long long)msStringByteLen((struct MsString*)result));
  MS_ASSERT_EQ(0, memcmp(msStringData((struct MsString*)result), nulExpected, sizeof(nulExpected)));

  result = msObjectBinaryOp(L, MS_OP_FLOORDIV, msNewFloat(L, -7.0), msNewFloat(L, 2.0));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_TRUE(fabs(msFloatValue(result) - -4.0) < 1e-12);
  result = msObjectBinaryOp(L, MS_OP_MOD, msNewFloat(L, 7.0), msNewFloat(L, -3.0));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_TRUE(fabs(msFloatValue(result) - -2.0) < 1e-12);

  const MsOpCode divisionOps[] = {MS_OP_DIV, MS_OP_FLOORDIV, MS_OP_MOD};
  for (size_t i = 0; i < sizeof(divisionOps) / sizeof(divisionOps[0]); ++i) {
    result = msObjectBinaryOp(L, divisionOps[i], msNewFloat(L, 1.0), msNewFloat(L, 0.0));
    MS_ASSERT_TRUE(result == NULL);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
    MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), "division by zero"));
    msStateClearError(L);
  }

  result = msObjectBinaryOp(L, MS_OP_SHR, msNewInt(L, -2), msNewInt(L, 1));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(-1, msIntWordValue(result));
  result = msObjectBinaryOp(L, MS_OP_SHR, msNewInt(L, INT64_MIN), msNewInt(L, 63));
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(-1, msIntWordValue(result));

  result = msObjectBinaryOp(L, MS_OP_BITAND, msNewFloat(L, 1.0), msNewFloat(L, 1.0));
  MS_ASSERT_TRUE(result == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "TypeError:") != NULL);
  msVmTestCloseState(L);
}

struct MsVmFixture {
  MsState* L;
  struct MsCoroutine co;
  struct MsProtoBuilder builder;
  struct MsProto* proto;
  struct MsObject* result;
  MsResult status;
};

static void msVmFixtureInit(struct MsVmFixture* fixture) {
  memset(fixture, 0, sizeof(*fixture));
  msMemResetStats();
  fixture->L = msNewState();
  MS_ASSERT_TRUE(fixture->L != NULL);
  if (fixture->L == NULL) {
    return;
  }
  msCoroutineInit(&fixture->co);
  msProtoBuilderInit(&fixture->builder);
  fixture->builder.proto.name = msStringFromCStr(&fixture->L->heap, "<test>");
  fixture->builder.proto.sourceFile = msStringFromCStr(&fixture->L->heap, "test.ms");
  fixture->builder.proto.stackSize = 8;
}

static void msVmFixtureDestroy(struct MsVmFixture* fixture) {
  msMemSetFailAfter(-1);
  msProtoFree(fixture->proto);
  msProtoBuilderDestroy(&fixture->builder);
  msCoroutineDestroy(&fixture->co);
  msVmTestCloseState(fixture->L);
}

static void msVmFixtureRun(struct MsVmFixture* fixture) {
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture->builder, &fixture->proto));
  fixture->status = msCallProto(fixture->L, &fixture->co, fixture->proto, 0, NULL, &fixture->result);
}

static struct MsObject* msVmFixtureTestInt(struct MsVmFixture* fixture, int64_t value) {
  struct MsObject* object = msNewInt(fixture->L, value);
  MS_ASSERT_TRUE(object != NULL);
  return object;
}

static void msVmFixtureTestConst(struct MsVmFixture* fixture, MsOpCode op) {
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, op, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(fixture);
  MS_ASSERT_EQ(MS_OK, fixture->status);
  MS_ASSERT_TRUE(fixture->result != NULL);
}

MS_TEST(vm, coroutineLifecycleAndNilReturn) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_TRUE(fixture.co.frames == NULL);
  MS_ASSERT_TRUE(fixture.co.stack == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);

  msVmFixtureTestConst(&fixture, MS_OP_LOAD_NIL);
  MS_ASSERT_TRUE(fixture.result == msNewNil(fixture.L));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, raiseStoresExceptionAndRestoresEntry) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* exception = msExceptionNew(fixture.L,
      msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR), msHeapNil(&fixture.L->heap));
  MS_ASSERT_TRUE(exception != NULL);
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, exception));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RAISE, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(fixture.L));
  MS_ASSERT_TRUE(msExceptionIsA(fixture.L, fixture.L->error,
      msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR)));
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  struct MsProto* callerProto = msVmTestRawProto();
  MS_ASSERT_TRUE(callerProto != NULL);
  MS_ASSERT_EQ(MS_OK, msVmPushFrame(fixture.L, &fixture.co, callerProto, 0, NULL));
  exception = msExceptionNew(fixture.L, msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR),
      msHeapNil(&fixture.L->heap));
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, exception));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RAISE, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));
  MS_ASSERT_EQ(MS_OK, msVmPushFrame(fixture.L, &fixture.co, fixture.proto, 0, NULL));
  int entryTop = fixture.co.stackTop;
  fixture.status = msVmRun(fixture.L, &fixture.co, 1);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(1, fixture.co.frameCount);
  MS_ASSERT_EQ(entryTop, fixture.co.stackTop);
  msProtoFree(callerProto);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  fixture.status = msVmRaiseFmt(fixture.L, &fixture.co, MS_EXC_VALUE_ERROR, "bad %d", 3);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(msExceptionIsA(fixture.L, fixture.L->error,
      msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR)));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "ValueError: bad 3"));
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  struct MsObject* invalidRaise = msNewCFunction(fixture.L,
      msStringFromCStr(&fixture.L->heap, "invalidRaise"), msVmTestCRaiseInt);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, invalidRaise));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(msExceptionIsA(fixture.L, fixture.L->error,
      msExceptionTypeOf(fixture.L, MS_EXC_TYPE_ERROR)));
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  exception = msExceptionNew(fixture.L, msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR),
      msHeapNil(&fixture.L->heap));
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, exception));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RERAISE, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(MS_TYPE_NIL, msObjectTag(((struct MsException*)fixture.L->error)->traceback));
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, excInfoPushesTypeValueAndTraceback) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* exception = msExceptionNew(fixture.L,
      msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR), msHeapNil(&fixture.L->heap));
  MS_ASSERT_TRUE(exception != NULL);
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, exception));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_EXC_INFO, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_LIST, 3, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(fixture.result));
  struct MsList* values = (struct MsList*)fixture.result;
  MS_ASSERT_EQ(3, msListLen(values));
  MS_ASSERT_TRUE(msListGetValue(fixture.L, values, 0)
      == (struct MsObject*)msExceptionTypeOf(fixture.L, MS_EXC_VALUE_ERROR));
  MS_ASSERT_TRUE(msListGetValue(fixture.L, values, 1) == exception);
  struct MsObject* traceback = msListGetValue(fixture.L, values, 2);
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(traceback));
  MS_ASSERT_TRUE(msListLen((struct MsList*)traceback) > 0);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, excInfoRejectsInvalidSlots) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_EXC_INFO, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L),
      "exception info local index out of bounds") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

#ifdef NDEBUG
  msVmFixtureInit(&fixture);
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 42)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_EXC_INFO, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L),
      "exception info requires an exception") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
#endif
}

MS_TEST(vm, booleanConstantsLoad) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msVmFixtureTestConst(&fixture, MS_OP_LOAD_TRUE);
  MS_ASSERT_EQ(MS_TYPE_BOOL, msObjectTag(fixture.result));
  MS_ASSERT_TRUE(msBoolValue(fixture.result));
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  msVmFixtureTestConst(&fixture, MS_OP_LOAD_FALSE);
  MS_ASSERT_EQ(MS_TYPE_BOOL, msObjectTag(fixture.result));
  MS_ASSERT_TRUE(!msBoolValue(fixture.result));
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, pushFrameBuildsWindowAndGrows) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.paramCount = 2;
  fixture.builder.proto.localCount = 4;
  fixture.builder.proto.stackSize = 70;
  struct MsObject* args[] = {
    msVmFixtureTestInt(&fixture, 10),
    msVmFixtureTestInt(&fixture, 20)
  };

  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 2, args);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(1, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.frames[0].baseIndex);
  MS_ASSERT_TRUE(fixture.co.frames[0].upvalues == NULL);
  MS_ASSERT_TRUE(fixture.co.stackCap >= 75);
  MS_ASSERT_TRUE(fixture.co.stack[0] == msNewNil(fixture.L));
  MS_ASSERT_TRUE(fixture.co.stack[1] == args[0]);
  MS_ASSERT_TRUE(fixture.co.stack[2] == args[1]);
  MS_ASSERT_TRUE(fixture.co.stack[3] == msNewNil(fixture.L));
  MS_ASSERT_TRUE(fixture.co.stack[4] == msNewNil(fixture.L));
  MS_ASSERT_EQ(5, fixture.co.stackTop);

  for (int i = 0; i < 11; ++i) {
    fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 2, args);
    MS_ASSERT_EQ(MS_OK, fixture.status);
  }
  MS_ASSERT_EQ(12, fixture.co.frameCount);
  MS_ASSERT_TRUE(fixture.co.framesCap >= 12);
  MS_ASSERT_TRUE(fixture.co.stackCap >= 130);
  for (int i = 0; i < fixture.co.frameCount; ++i) {
    int base = i * 5 + 1;
    MS_ASSERT_EQ(base, fixture.co.frames[i].baseIndex);
    MS_ASSERT_TRUE(fixture.co.stack[base - 1] == msNewNil(fixture.L));
    MS_ASSERT_EQ(10, msIntWordValue(fixture.co.stack[base]));
    MS_ASSERT_EQ(20, msIntWordValue(fixture.co.stack[base + 1]));
    MS_ASSERT_TRUE(fixture.co.stack[base + 2] == msNewNil(fixture.L));
    MS_ASSERT_TRUE(fixture.co.stack[base + 3] == msNewNil(fixture.L));
  }
  MS_ASSERT_EQ(60, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, pushFrameValidatesArgumentsAndLimits) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.paramCount = 2;
  fixture.builder.proto.localCount = 4;
  struct MsObject* args[] = {
    msVmFixtureTestInt(&fixture, 10),
    msVmFixtureTestInt(&fixture, 20)
  };

  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 1, args);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  MS_ASSERT_TRUE(fixture.co.frames == NULL);
  MS_ASSERT_TRUE(fixture.co.stack == NULL);

  msStateClearError(fixture.L);
  fixture.builder.proto.stackSize = MS_VM_STACK_MAX_CAP;
  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 2, args);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "stack overflow") != NULL);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, pushFrameRelocatesAliasedArguments) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.paramCount = 2;
  fixture.builder.proto.localCount = 60;
  fixture.builder.proto.stackSize = 3;
  struct MsObject* args[] = {
    msVmFixtureTestInt(&fixture, 10),
    msVmFixtureTestInt(&fixture, 20)
  };
  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 2, args);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(64, fixture.co.stackCap);
  MS_ASSERT_TRUE(fixture.co.scratch != NULL);
  MS_ASSERT_TRUE(fixture.co.scratchCap >= 2);
  if (fixture.co.scratch != NULL) {
    MS_ASSERT_TRUE(fixture.co.scratch[0] == args[0]);
    MS_ASSERT_TRUE(fixture.co.scratch[1] == args[1]);
  }
  struct MsObject** oldStack = fixture.co.stack;
  struct MsCallFrame* oldFrames = fixture.co.frames;
  struct MsCallFrame* newFrames = msAlloc((size_t)fixture.co.framesCap * sizeof(*newFrames));
  MS_ASSERT_TRUE(newFrames != NULL);
  memcpy(newFrames, oldFrames, (size_t)fixture.co.framesCap * sizeof(*newFrames));
  fixture.co.frames = newFrames;
  void* guard = msAlloc(512);
  MS_ASSERT_TRUE(guard != NULL);

  fixture.builder.proto.localCount = 4;
  fixture.builder.proto.stackSize = 70;
  fixture.co.frameCount = fixture.co.framesCap;
  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto,
      2, &fixture.co.stack[1]);
  msFree(guard);
  msFree(oldFrames);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(oldStack != fixture.co.stack);
  MS_ASSERT_EQ(10, msIntWordValue(fixture.co.stack[1]));
  MS_ASSERT_EQ(20, msIntWordValue(fixture.co.stack[2]));
  MS_ASSERT_TRUE(fixture.co.stack[60] == msNewNil(fixture.L));
  MS_ASSERT_EQ(62, fixture.co.frames[fixture.co.frameCount - 1].baseIndex);
  MS_ASSERT_EQ(10, msIntWordValue(fixture.co.stack[62]));
  MS_ASSERT_EQ(20, msIntWordValue(fixture.co.stack[63]));
  MS_ASSERT_TRUE(fixture.co.stack[64] == msNewNil(fixture.L));
  MS_ASSERT_TRUE(fixture.co.stack[65] == msNewNil(fixture.L));
  MS_ASSERT_EQ(66, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, pushFrameGrowsScratchWithAliasedArguments) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.paramCount = 10;
  fixture.builder.proto.localCount = 12;
  fixture.builder.proto.stackSize = 60;
  fixture.co.stack = msAlloc(MS_VM_STACK_INIT_CAP * sizeof(*fixture.co.stack));
  MS_ASSERT_TRUE(fixture.co.stack != NULL);
  fixture.co.stackCap = MS_VM_STACK_INIT_CAP;
  fixture.co.stack[0] = msNewNil(fixture.L);
  for (int i = 0; i < 10; ++i) {
    fixture.co.stack[i + 1] = msVmFixtureTestInt(&fixture, i + 1);
  }
  fixture.co.stackTop = 11;
  void* guard = msAlloc(512);
  MS_ASSERT_TRUE(guard != NULL);

  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto,
      10, &fixture.co.stack[1]);
  msFree(guard);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(16, fixture.co.scratchCap);
  MS_ASSERT_EQ(128, fixture.co.stackCap);
  MS_ASSERT_EQ(1, fixture.co.frameCount);
  MS_ASSERT_EQ(24, fixture.co.stackTop);
  for (int i = 0; i < 10; ++i) {
    MS_ASSERT_EQ(i + 1, msIntWordValue(fixture.co.stack[i + 12]));
  }
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, pushFrameOomMatchesErrorState) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.localCount = 0;
  fixture.builder.proto.stackSize = 0;
  msMemSetFailAfter(0);
  fixture.status = msVmPushFrame(fixture.L, &fixture.co, &fixture.builder.proto, 0, NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, runValidatesStopDepthAndRecoversAfterUnderflow) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.status = msVmRun(fixture.L, &fixture.co, 0);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  fixture.status = msVmRun(fixture.L, &fixture.co, -1);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  fixture.status = msVmRun(fixture.L, &fixture.co, 1);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);

  msStateClearError(fixture.L);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "test.ms:0: evaluation stack underflow"));
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, constantsLocalsGlobalsAndMove) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.localCount = 2;
  const char* globalName = "a-global-name-longer-than-thirty-two-bytes";
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 40)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 2)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, globalName)));

  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_NOP, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 1, 0));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_MOVE, 0, 1));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(7, msProtoEmitABC(&fixture.builder, MS_OP_STORE_GLOBAL, 0, 2));
  MS_ASSERT_EQ(8, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 2));
  MS_ASSERT_EQ(9, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(2, msIntWordValue(fixture.result));
  struct MsString* sameName = msStringFromCStr(&fixture.L->heap, globalName);
  MS_ASSERT_TRUE(msStateGetGlobal(fixture.L, sameName) == fixture.result);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, jumpBackEdgeComputesLoop) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.localCount = 2;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 0)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 6)));

  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 1, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 1, 0));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture.builder, MS_OP_ADD, 0, 0));
  MS_ASSERT_EQ(7, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(8, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 1, 0));
  MS_ASSERT_EQ(9, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(10, msProtoEmitABC(&fixture.builder, MS_OP_ADD, 0, 0));
  MS_ASSERT_EQ(11, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 1, 0));
  MS_ASSERT_EQ(12, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 1, 0));
  MS_ASSERT_EQ(13, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(14, msProtoEmitABC(&fixture.builder, MS_OP_LT, 0, 0));
  MS_ASSERT_EQ(15, msProtoEmitSAx(&fixture.builder, MS_OP_JUMP_IF_FALSE, 1));
  MS_ASSERT_EQ(16, msProtoEmitSAx(&fixture.builder, MS_OP_JUMP, -13));
  MS_ASSERT_EQ(17, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(18, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(15, msIntWordValue(fixture.result));
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmFixtureTestConditionValue(struct MsVmFixture* fixture, int valueIndex) {
  switch (valueIndex) {
    case 0:
      return msNewNil(fixture->L);
    case 1:
      return msNewBool(fixture->L, false);
    case 2:
      return msVmFixtureTestInt(fixture, 0);
    case 3:
      return (struct MsObject*)msFloatNew(&fixture->L->heap, 0.0);
    case 4:
      return (struct MsObject*)msStringFromCStr(&fixture->L->heap, "");
    case 5:
      return msNewBool(fixture->L, true);
    case 6:
      return msVmFixtureTestInt(fixture, -1);
    case 7:
      return (struct MsObject*)msFloatNew(&fixture->L->heap, 0.5);
    case 8:
      return (struct MsObject*)msStringFromCStr(&fixture->L->heap, "value");
    default:
      return NULL;
  }
}

MS_TEST(vm, conditionalJumpsCoverTruthiness) {
  const MsOpCode jumpOps[] = {MS_OP_JUMP_IF_FALSE, MS_OP_JUMP_IF_TRUE, MS_OP_JUMP_IF_NIL};
  const bool truthy[] = {false, false, false, false, false, true, true, true, true};
  for (size_t opIndex = 0; opIndex < sizeof(jumpOps) / sizeof(jumpOps[0]); ++opIndex) {
    for (int valueIndex = 0; valueIndex < 9; ++valueIndex) {
      struct MsVmFixture fixture;
      msVmFixtureInit(&fixture);
      struct MsObject* value = msVmFixtureTestConditionValue(&fixture, valueIndex);
      MS_ASSERT_TRUE(value != NULL);
      MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, value));
      MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 10)));
      MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 20)));
      MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
      MS_ASSERT_EQ(1, msProtoEmitSAx(&fixture.builder, jumpOps[opIndex], 2));
      MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
      MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
      MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
      MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
      msVmFixtureRun(&fixture);

      bool shouldJump = jumpOps[opIndex] == MS_OP_JUMP_IF_NIL
          ? valueIndex == 0
          : truthy[valueIndex] == (jumpOps[opIndex] == MS_OP_JUMP_IF_TRUE);
      MS_ASSERT_EQ(MS_OK, fixture.status);
      MS_ASSERT_EQ(shouldJump ? 20 : 10, msIntWordValue(fixture.result));
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(1, fixture.co.stackTop);
      msVmFixtureDestroy(&fixture);
    }
  }
}

MS_TEST(vm, undefinedGlobalReportsLocationAndRestores) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "missing")));
  msProtoSetLine(&fixture.builder, 9);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "undefined name 'missing'") != NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "test.ms:9") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, invalidOperandsReportRuntimeErrors) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "constant index out of bounds") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_MOVE, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "local index out of bounds") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid global name") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static void msVmFixtureRunBinary(struct MsVmFixture* fixture, MsOpCode op,
    struct MsObject* lhs, struct MsObject* rhs) {
  int lhsIndex = msProtoAddConst(&fixture->builder, lhs);
  int rhsIndex = msProtoAddConst(&fixture->builder, rhs);
  MS_ASSERT_EQ(0, lhsIndex);
  MS_ASSERT_TRUE(rhsIndex >= 0);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)rhsIndex));
  msProtoSetLine(&fixture->builder, 17);
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture->builder, op, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(fixture);
}

static void msVmFixtureRunUnary(struct MsVmFixture* fixture, MsOpCode op, struct MsObject* value) {
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture->builder, value));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture->builder, 17);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, op, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(fixture);
}

struct MsVmIntBinaryCase {
  MsOpCode op;
  int64_t lhs;
  int64_t rhs;
  int64_t expected;
};

MS_TEST(vm, integerArithmeticAndShiftBoundaries) {
  const struct MsVmIntBinaryCase cases[] = {
    {MS_OP_ADD, 20, 22, 42},
    {MS_OP_ADD, INT64_MAX, 0, INT64_MAX},
    {MS_OP_ADD, INT64_MIN, 0, INT64_MIN},
    {MS_OP_SUB, 20, 22, -2},
    {MS_OP_SUB, INT64_MIN, 0, INT64_MIN},
    {MS_OP_MUL, -6, 7, -42},
    {MS_OP_MUL, INT64_MIN, 1, INT64_MIN},
    {MS_OP_FLOORDIV, -7, 2, -4},
    {MS_OP_FLOORDIV, 7, -2, -4},
    {MS_OP_MOD, -7, 2, 1},
    {MS_OP_MOD, 7, -3, -2},
    {MS_OP_POW, 2, 10, 1024},
    {MS_OP_POW, 2, 62, INT64_MAX / 2 + 1},
    {MS_OP_POW, -2, 63, INT64_MIN},
    {MS_OP_BITAND, 12, 10, 8},
    {MS_OP_BITOR, 12, 3, 15},
    {MS_OP_BITXOR, 12, 10, 6},
    {MS_OP_SHL, -3, 2, -12},
    {MS_OP_SHL, 1, 0, 1},
    {MS_OP_SHL, -1, 0, -1},
    {MS_OP_SHL, 0, 63, 0},
    {MS_OP_SHL, -1, 63, INT64_MIN},
    {MS_OP_SHL, 1, 62, INT64_MAX / 2 + 1},
    {MS_OP_SHR, -7, 2, -2},
    {MS_OP_SHR, INT64_MIN, 63, -1},
    {MS_OP_SHR, INT64_MAX, 63, 0},
    {MS_OP_SHR, -7, 0, -7},
    {MS_OP_SHR, 7, 0, 7}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, cases[i].op,
        msVmFixtureTestInt(&fixture, cases[i].lhs), msVmFixtureTestInt(&fixture, cases[i].rhs));
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(MS_TYPE_INT, msObjectTag(fixture.result));
      MS_ASSERT_EQ(cases[i].expected, msIntWordValue(fixture.result));
    }
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

struct MsVmNumericCase {
  MsOpCode op;
  double lhs;
  double rhs;
  double expected;
  bool lhsIsInt;
  bool rhsIsInt;
};

static struct MsObject* msVmFixtureNumericValue(struct MsVmFixture* fixture, double value, bool isInt) {
  return isInt ? msVmFixtureTestInt(fixture, (int64_t)value) : msNewFloat(fixture->L, value);
}

MS_TEST(vm, numericArithmeticPromotesToFloat) {
  const struct MsVmNumericCase cases[] = {
    {MS_OP_ADD, 1, 2.5, 3.5, true, false},
    {MS_OP_ADD, 1.5, 2, 3.5, false, true},
    {MS_OP_ADD, 1.25, 2.5, 3.75, false, false},
    {MS_OP_SUB, 5, 2.5, 2.5, true, false},
    {MS_OP_SUB, 5.5, 2, 3.5, false, true},
    {MS_OP_SUB, 5.5, 2.25, 3.25, false, false},
    {MS_OP_MUL, -3, 2.5, -7.5, true, false},
    {MS_OP_MUL, -3.5, 2, -7, false, true},
    {MS_OP_MUL, -1.5, 2, -3, false, false},
    {MS_OP_DIV, 10, 4, 2.5, true, true},
    {MS_OP_DIV, 10, 4, 2.5, true, false},
    {MS_OP_DIV, 10, 4, 2.5, false, true},
    {MS_OP_DIV, 5, 2, 2.5, false, false},
    {MS_OP_FLOORDIV, -7, 2, -4, true, false},
    {MS_OP_FLOORDIV, -7, 2, -4, false, true},
    {MS_OP_FLOORDIV, -7, 2, -4, false, false},
    {MS_OP_MOD, 7, -3, -2, true, false},
    {MS_OP_MOD, 7, -3, -2, false, true},
    {MS_OP_MOD, 7, -3, -2, false, false},
    {MS_OP_POW, 2, -2, 0.25, true, true},
    {MS_OP_POW, 2, -2, 0.25, true, false},
    {MS_OP_POW, 2, -2, 0.25, false, true},
    {MS_OP_POW, 2, 3, 8, false, false}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, cases[i].op,
        msVmFixtureNumericValue(&fixture, cases[i].lhs, cases[i].lhsIsInt),
        msVmFixtureNumericValue(&fixture, cases[i].rhs, cases[i].rhsIsInt));
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(MS_TYPE_FLOAT, msObjectTag(fixture.result));
      double actual = msFloatValue(fixture.result);
      if (actual != cases[i].expected) {
        printf("numeric case %zu (op %d): expected %.17g, actual %.17g\n",
            i, (int)cases[i].op, cases[i].expected, actual);
      }
      MS_ASSERT_TRUE(actual == cases[i].expected);
    }
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

struct MsVmIntErrorCase {
  MsOpCode op;
  int64_t lhs;
  int64_t rhs;
  const char* message;
};

static void msVmFixtureAssertError(struct MsVmFixture* fixture, const char* message) {
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture->status);
  MS_ASSERT_TRUE(fixture->result == NULL);
  const char* actual = msStateErrorMessage(fixture->L);
  MS_ASSERT_TRUE(actual != NULL);
  if (actual != NULL) {
    MS_ASSERT_TRUE(strstr(actual, message) != NULL);
    MS_ASSERT_TRUE(strstr(actual, "test.ms:17") != NULL);
  }
  MS_ASSERT_EQ(0, fixture->co.frameCount);
  MS_ASSERT_EQ(0, fixture->co.stackTop);
  msStateClearError(fixture->L);
}

MS_TEST(vm, arithmeticErrorsRestoreCoroutine) {
  const struct MsVmIntErrorCase cases[] = {
    {MS_OP_DIV, 1, 0, "division by zero"},
    {MS_OP_FLOORDIV, 1, 0, "division by zero"},
    {MS_OP_MOD, 1, 0, "division by zero"},
    {MS_OP_SHL, 1, -1, "invalid shift count"},
    {MS_OP_SHR, 1, 64, "invalid shift count"},
    {MS_OP_ADD, INT64_MAX, 1, "integer overflow"},
    {MS_OP_ADD, INT64_MIN, -1, "integer overflow"},
    {MS_OP_SUB, INT64_MIN, 1, "integer overflow"},
    {MS_OP_MUL, INT64_MIN, -1, "integer overflow"},
    {MS_OP_FLOORDIV, INT64_MIN, -1, "integer overflow"},
    {MS_OP_MOD, INT64_MIN, -1, "integer overflow"},
    {MS_OP_POW, 2, 63, "integer overflow"},
    {MS_OP_SHL, 1, 63, "integer overflow"},
    {MS_OP_SHL, -2, 63, "integer overflow"}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, cases[i].op,
        msVmFixtureTestInt(&fixture, cases[i].lhs), msVmFixtureTestInt(&fixture, cases[i].rhs));
    msVmFixtureAssertError(&fixture, cases[i].message);
    msVmFixtureDestroy(&fixture);
  }

  const MsOpCode zeroDivisionOps[] = {MS_OP_DIV, MS_OP_FLOORDIV, MS_OP_MOD};
  const double zeroes[] = {0.0, -0.0};
  for (size_t opIndex = 0; opIndex < sizeof(zeroDivisionOps) / sizeof(zeroDivisionOps[0]); ++opIndex) {
    for (size_t zeroIndex = 0; zeroIndex < sizeof(zeroes) / sizeof(zeroes[0]); ++zeroIndex) {
      struct MsVmFixture fixture;
      msVmFixtureInit(&fixture);
      msVmFixtureRunBinary(&fixture, zeroDivisionOps[opIndex],
          msNewFloat(fixture.L, 1.0), msNewFloat(fixture.L, zeroes[zeroIndex]));
      msVmFixtureAssertError(&fixture, "division by zero");
      msVmFixtureDestroy(&fixture);
    }
  }

  const MsOpCode bitwiseOps[] = {MS_OP_BITAND, MS_OP_BITOR, MS_OP_BITXOR, MS_OP_SHL, MS_OP_SHR};
  for (size_t i = 0; i < sizeof(bitwiseOps) / sizeof(bitwiseOps[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, bitwiseOps[i], msNewFloat(fixture.L, 1.0), msNewFloat(fixture.L, 1.0));
    msVmFixtureAssertError(&fixture, "TypeError:");
    msVmFixtureDestroy(&fixture);
  }
}

struct MsVmIntUnaryCase {
  MsOpCode op;
  int64_t value;
  int64_t expected;
};

MS_TEST(vm, unaryArithmeticAndTruthiness) {
  const struct MsVmIntUnaryCase cases[] = {
    {MS_OP_NEG, 42, -42},
    {MS_OP_NEG, -42, 42},
    {MS_OP_NEG, INT64_MAX, INT64_MIN + 1},
    {MS_OP_NEG, INT64_MIN + 1, INT64_MAX},
    {MS_OP_INVERT, 0, -1},
    {MS_OP_INVERT, -1, 0}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunUnary(&fixture, cases[i].op, msVmFixtureTestInt(&fixture, cases[i].value));
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(MS_TYPE_INT, msObjectTag(fixture.result));
      MS_ASSERT_EQ(cases[i].expected, msIntWordValue(fixture.result));
    }
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }

  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msVmFixtureRunUnary(&fixture, MS_OP_NEG, msNewFloat(fixture.L, 2.5));
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(MS_TYPE_FLOAT, msObjectTag(fixture.result));
    MS_ASSERT_TRUE(msFloatValue(fixture.result) == -2.5);
  }
  msVmFixtureDestroy(&fixture);

  struct MsObject* notValues[4];
  const bool notExpected[] = {true, true, false, false};
  for (int i = 0; i < 4; ++i) {
    msVmFixtureInit(&fixture);
    notValues[0] = msNewNil(fixture.L);
    notValues[1] = (struct MsObject*)msStringFromCStr(&fixture.L->heap, "");
    notValues[2] = (struct MsObject*)msStringFromCStr(&fixture.L->heap, "value");
    notValues[3] = msVmFixtureTestInt(&fixture, 1);
    msVmFixtureRunUnary(&fixture, MS_OP_NOT, notValues[i]);
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(MS_TYPE_BOOL, msObjectTag(fixture.result));
      MS_ASSERT_TRUE(msBoolValue(fixture.result) == notExpected[i]);
    }
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }

  msVmFixtureInit(&fixture);
  msVmFixtureRunUnary(&fixture, MS_OP_NEG, msVmFixtureTestInt(&fixture, INT64_MIN));
  msVmFixtureAssertError(&fixture, "integer overflow");
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  msVmFixtureRunUnary(&fixture, MS_OP_INVERT, msNewFloat(fixture.L, 1.0));
  msVmFixtureAssertError(&fixture, "TypeError:");
  msVmFixtureDestroy(&fixture);
}

struct MsVmComparisonCase {
  MsOpCode op;
  int64_t lhsInt;
  double lhsFloat;
  bool lhsIsInt;
  int64_t rhsInt;
  double rhsFloat;
  bool rhsIsInt;
  bool expected;
};

static struct MsObject* msVmFixtureComparisonValue(struct MsVmFixture* fixture,
    int64_t intValue, double floatValue, bool isInt) {
  return isInt ? msVmFixtureTestInt(fixture, intValue) : msNewFloat(fixture->L, floatValue);
}

static void msVmFixtureAssertBool(struct MsVmFixture* fixture, bool expected) {
  MS_ASSERT_EQ(MS_OK, fixture->status);
  MS_ASSERT_TRUE(fixture->result != NULL);
  if (fixture->result != NULL) {
    MS_ASSERT_EQ(MS_TYPE_BOOL, msObjectTag(fixture->result));
    MS_ASSERT_TRUE(msBoolValue(fixture->result) == expected);
  }
  MS_ASSERT_EQ(0, fixture->co.frameCount);
  MS_ASSERT_EQ(1, fixture->co.stackTop);
}

static void msVmTestComparisonCase(const struct MsVmComparisonCase* testCase) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msVmFixtureRunBinary(&fixture, testCase->op,
      msVmFixtureComparisonValue(&fixture, testCase->lhsInt, testCase->lhsFloat, testCase->lhsIsInt),
      msVmFixtureComparisonValue(&fixture, testCase->rhsInt, testCase->rhsFloat, testCase->rhsIsInt));
  msVmFixtureAssertBool(&fixture, testCase->expected);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, numericComparisonsAreExact) {
  const MsOpCode ops[] = {MS_OP_EQ, MS_OP_NE, MS_OP_LT, MS_OP_LE, MS_OP_GT, MS_OP_GE};
  const bool equalExpected[] = {true, false, false, true, false, true};
  const bool lessExpected[] = {false, true, true, true, false, false};
  for (int kind = 0; kind < 4; ++kind) {
    for (int relation = 0; relation < 2; ++relation) {
      for (size_t opIndex = 0; opIndex < sizeof(ops) / sizeof(ops[0]); ++opIndex) {
        double rhs = relation == 0 ? 2.0 : 3.0;
        struct MsVmComparisonCase testCase = {
          .op = ops[opIndex],
          .lhsInt = 2,
          .lhsFloat = 2.0,
          .lhsIsInt = kind == 0 || kind == 2,
          .rhsInt = (int64_t)rhs,
          .rhsFloat = rhs,
          .rhsIsInt = kind == 0 || kind == 3,
          .expected = relation == 0 ? equalExpected[opIndex] : lessExpected[opIndex]
        };
        msVmTestComparisonCase(&testCase);
      }
    }
  }

  const int64_t aboveDoubleExact = INT64_C(9007199254740993);
  const double nearestDouble = 9007199254740992.0;
  const struct MsVmComparisonCase cases[] = {
    {MS_OP_EQ, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, false},
    {MS_OP_NE, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, true},
    {MS_OP_LT, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, false},
    {MS_OP_LE, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, false},
    {MS_OP_GT, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, true},
    {MS_OP_GE, aboveDoubleExact, 0.0, true, 0, nearestDouble, false, true},
    {MS_OP_EQ, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, false},
    {MS_OP_NE, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, true},
    {MS_OP_LT, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, true},
    {MS_OP_LE, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, true},
    {MS_OP_GT, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, false},
    {MS_OP_GE, 0, nearestDouble, false, aboveDoubleExact, 0.0, true, false},
    {MS_OP_LT, INT64_C(9007199254740992), 0.0, true, 0, nearestDouble, false, false},
    {MS_OP_LE, INT64_C(9007199254740992), 0.0, true, 0, nearestDouble, false, true},
    {MS_OP_LT, -2, 0.0, true, 0, -1.5, false, true},
    {MS_OP_GT, -1, 0.0, true, 0, -1.5, false, true},
    {MS_OP_LT, 1, 0.0, true, 0, 1.5, false, true},
    {MS_OP_GT, 1, 0.0, true, 0, 0.5, false, true},
    {MS_OP_LT, 0, -1.5, false, -2, 0.0, true, false},
    {MS_OP_GT, 0, -1.5, false, -1, 0.0, true, false},
    {MS_OP_LT, 0, 1.5, false, 1, 0.0, true, false},
    {MS_OP_GT, 0, 0.5, false, 1, 0.0, true, false}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    msVmTestComparisonCase(&cases[i]);
  }
}

MS_TEST(vm, nanZeroAndBoundaryComparisons) {
  const struct MsVmComparisonCase cases[] = {
    {MS_OP_EQ, 0, NAN, false, 0, NAN, false, false},
    {MS_OP_NE, 0, NAN, false, 0, NAN, false, true},
    {MS_OP_LT, 0, NAN, false, 0, 0.0, false, false},
    {MS_OP_LE, 0, 0.0, false, 0, NAN, false, false},
    {MS_OP_GT, 0, NAN, false, 0, 0.0, false, false},
    {MS_OP_GE, 0, 0.0, false, 0, NAN, false, false},
    {MS_OP_EQ, 1, 0.0, true, 0, NAN, false, false},
    {MS_OP_NE, 0, NAN, false, 1, 0.0, true, true},
    {MS_OP_LT, 1, 0.0, true, 0, NAN, false, false},
    {MS_OP_EQ, 0, -0.0, false, 0, 0.0, false, true},
    {MS_OP_NE, 0, -0.0, false, 0, 0.0, false, false},
    {MS_OP_LE, 0, -0.0, false, 0, 0.0, false, true},
    {MS_OP_GE, 0, -0.0, false, 0, 0.0, false, true},
    {MS_OP_LT, INT64_MAX, 0.0, true, 0, INFINITY, false, true},
    {MS_OP_GT, INT64_MIN, 0.0, true, 0, -INFINITY, false, true},
    {MS_OP_GT, 0, INFINITY, false, INT64_MAX, 0.0, true, true},
    {MS_OP_LT, 0, -INFINITY, false, INT64_MIN, 0.0, true, true},
    {MS_OP_LT, INT64_MAX, 0.0, true, 0, 9223372036854775808.0, false, true},
    {MS_OP_GT, 0, 9223372036854775808.0, false, INT64_MAX, 0.0, true, true},
    {MS_OP_EQ, INT64_MIN, 0.0, true, 0, -9223372036854775808.0, false, true},
    {MS_OP_LE, INT64_MIN, 0.0, true, 0, -9223372036854775808.0, false, true},
    {MS_OP_GE, INT64_MIN, 0.0, true, 0, -9223372036854775808.0, false, true},
    {MS_OP_GT, INT64_MIN, 0.0, true, 0, -9223372036854777856.0, false, true},
    {MS_OP_LT, 0, -9223372036854777856.0, false, INT64_MIN, 0.0, true, true}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    msVmTestComparisonCase(&cases[i]);
  }
}

static void msVmFixtureRunBinaryArgs(struct MsVmFixture* fixture, MsOpCode op,
    struct MsObject* lhs, struct MsObject* rhs) {
  fixture->builder.proto.paramCount = 2;
  fixture->builder.proto.localCount = 2;
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_LOCAL, 1, 0));
  msProtoSetLine(&fixture->builder, 17);
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture->builder, op, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture->builder, &fixture->proto));
  struct MsObject* args[] = {lhs, rhs};
  fixture->status = msCallProto(fixture->L, &fixture->co, fixture->proto, 2, args, &fixture->result);
}

MS_TEST(vm, stringComparisonsAndIdentity) {
  const MsOpCode ops[] = {MS_OP_LT, MS_OP_LE, MS_OP_GT, MS_OP_GE, MS_OP_NE, MS_OP_EQ};
  const bool expected[] = {true, true, false, false, true, false};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, ops[i],
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "abc"),
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "abd"));
    msVmFixtureAssertBool(&fixture, expected[i]);
    msVmFixtureDestroy(&fixture);
  }

  const char* longString = "a-long-string-with-shared-contents-but-distinct-object-identities";
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* lhs = (struct MsObject*)msStringFromCStr(&fixture.L->heap, longString);
  struct MsObject* rhs = (struct MsObject*)msStringFromCStr(&fixture.L->heap, longString);
  MS_ASSERT_TRUE(lhs != rhs);
  msVmFixtureRunBinaryArgs(&fixture, MS_OP_EQ, lhs, rhs);
  msVmFixtureAssertBool(&fixture, true);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  lhs = (struct MsObject*)msStringFromCStr(&fixture.L->heap, longString);
  rhs = (struct MsObject*)msStringFromCStr(&fixture.L->heap, longString);
  MS_ASSERT_TRUE(lhs != rhs);
  msVmFixtureRunBinaryArgs(&fixture, MS_OP_IS, lhs, rhs);
  msVmFixtureAssertBool(&fixture, false);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  msVmFixtureRunBinary(&fixture, MS_OP_IS, msNewNil(fixture.L), msNewNil(fixture.L));
  msVmFixtureAssertBool(&fixture, true);
  msVmFixtureDestroy(&fixture);
}

static void msVmFixtureRunChain(struct MsVmFixture* fixture,
    int64_t lhs, int64_t middle, int64_t rhs) {
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, lhs)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, middle)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, rhs)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture->builder, MS_OP_CMP_CHAIN, MS_OP_LT, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture->builder, MS_OP_LT, 0, 0));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(6, fixture->builder.proto.codeLen);
  MS_ASSERT_TRUE(msOpDecodeOp(fixture->builder.proto.code[5]) == MS_OP_RETURN);
  msVmFixtureRun(fixture);
}

MS_TEST(vm, comparisonChainsJumpToSharedReturn) {
  const int64_t values[][3] = {{1, 2, 3}, {1, 3, 2}, {2, 1, 0}};
  const bool expected[] = {true, false, false};
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunChain(&fixture, values[i][0], values[i][1], values[i][2]);
    msVmFixtureAssertBool(&fixture, expected[i]);
    msVmFixtureDestroy(&fixture);
  }
}

static void msVmFixtureRunChainDivisionTail(struct MsVmFixture* fixture, int64_t lhs, int64_t middle) {
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, lhs)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, middle)));
  int oneIndex = msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, 1));
  int zeroIndex = msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, 0));
  MS_ASSERT_TRUE(oneIndex >= 0);
  MS_ASSERT_TRUE(zeroIndex >= 0);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture->builder, MS_OP_CMP_CHAIN, MS_OP_LT, 4));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)oneIndex));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)zeroIndex));
  msProtoSetLine(&fixture->builder, 17);
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture->builder, MS_OP_DIV, 0, 0));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture->builder, MS_OP_LT, 0, 0));
  MS_ASSERT_EQ(7, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(8, fixture->builder.proto.codeLen);
  MS_ASSERT_TRUE(msOpDecodeOp(fixture->builder.proto.code[7]) == MS_OP_RETURN);
  msVmFixtureRun(fixture);
}

MS_TEST(vm, comparisonChainShortCircuitsErrorTail) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msVmFixtureRunChainDivisionTail(&fixture, 2, 1);
  msVmFixtureAssertBool(&fixture, false);
  MS_ASSERT_TRUE(msStateErrorMessage(fixture.L) == NULL);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  msVmFixtureRunChainDivisionTail(&fixture, 1, 2);
  msVmFixtureAssertError(&fixture, "division by zero");
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, invalidComparisonChainOpcodeRestoresCoroutine) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msProtoSetLine(&fixture.builder, 23);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_CMP_CHAIN, MS_OP_ADD, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid comparison chain opcode") != NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "test.ms:23") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);

  msStateClearError(fixture.L);
  struct MsProto* recovery = msVmTestRawProto();
  MS_ASSERT_TRUE(recovery != NULL);
  fixture.status = msCallProto(fixture.L, &fixture.co, recovery, 0, NULL, &fixture.result);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result == msNewNil(fixture.L));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msProtoFree(recovery);
  msVmFixtureDestroy(&fixture);
}

static void msVmTestCallProtoBuilderInit(MsState* L, struct MsProtoBuilder* builder, int stackSize) {
  msProtoBuilderInit(builder);
  builder->proto.name = msStringFromCStr(&L->heap, "<call-test>");
  builder->proto.sourceFile = msStringFromCStr(&L->heap, "test.ms");
  builder->proto.stackSize = stackSize;
}

static void msVmFixtureInitMakeFunction(struct MsVmFixture* fixture, MsOpCode op,
    int paramCount, int defaultCount, int suppliedCount) {
  msVmFixtureInit(fixture);
  struct MsProtoBuilder childBuilder;
  msVmTestCallProtoBuilderInit(fixture->L, &childBuilder, 1);
  childBuilder.proto.paramCount = paramCount;
  childBuilder.proto.localCount = paramCount;
  childBuilder.proto.defaultCount = defaultCount;
  MS_ASSERT_EQ(0, msProtoEmitABC(&childBuilder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&childBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* childProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&childBuilder, &childProto));
  MS_ASSERT_EQ(0, msProtoAddProto(&fixture->builder, childProto));
  for (int i = 0; i < suppliedCount; ++i) {
    MS_ASSERT_EQ(i + 1, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, 41 + i)));
    MS_ASSERT_EQ(i, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)(i + 1)));
  }
  MS_ASSERT_EQ(suppliedCount, msProtoEmitABC(&fixture->builder, op, 0, 0));
  MS_ASSERT_EQ(suppliedCount + 1, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
}

MS_TEST(vm, makeFunctionWithDefaultsOwnsValues) {
  const MsOpCode ops[] = {MS_OP_MAKE_FUNCTION, MS_OP_MAKE_LAMBDA};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInitMakeFunction(&fixture, ops[i], 3, 2, 2);
    msVmFixtureRun(&fixture);

    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_EQ(MS_TYPE_FUNCTION, msObjectTag(fixture.result));
    struct MsFunction* function = (struct MsFunction*)fixture.result;
    MS_ASSERT_EQ(2, function->defaultsLen);
    MS_ASSERT_TRUE(function->defaults != NULL);
    MS_ASSERT_TRUE(function->defaults[0] == fixture.proto->consts[1]);
    MS_ASSERT_TRUE(function->defaults[1] == fixture.proto->consts[2]);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    MS_ASSERT_TRUE(fixture.co.stack[0] == fixture.result);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, makeFunctionAllocationOomRestores) {
  const MsOpCode ops[] = {MS_OP_MAKE_FUNCTION, MS_OP_MAKE_LAMBDA};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    for (int64_t failAfter = 0; failAfter <= 1; ++failAfter) {
      struct MsVmFixture fixture;
      msVmFixtureInitMakeFunction(&fixture, ops[i], 3, 2, 2);
      msVmFixtureRun(&fixture);
      MS_ASSERT_EQ(MS_OK, fixture.status);
      fixture.co.stackTop = 0;
      fixture.result = NULL;

      msMemSetFailAfter(failAfter);
      fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
      msMemSetFailAfter(-1);
      MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
      MS_ASSERT_TRUE(fixture.result == NULL);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      msVmFixtureDestroy(&fixture);
    }
  }
}

MS_TEST(vm, makeFunctionRejectsInvalidDefaultCounts) {
  const MsOpCode ops[] = {MS_OP_MAKE_FUNCTION, MS_OP_MAKE_LAMBDA};
  const int defaultCounts[] = {-1, 2};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    for (size_t j = 0; j < sizeof(defaultCounts) / sizeof(defaultCounts[0]); ++j) {
      struct MsVmFixture fixture;
      msVmFixtureInitMakeFunction(&fixture, ops[i], 1, defaultCounts[j], 0);
      msVmFixtureRun(&fixture);

      MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
      MS_ASSERT_TRUE(fixture.result == NULL);
      MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid function default count") != NULL);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      msVmFixtureDestroy(&fixture);
    }
  }
}

MS_TEST(vm, makeFunctionValidatesEvaluationStack) {
  const MsOpCode ops[] = {MS_OP_MAKE_FUNCTION, MS_OP_MAKE_LAMBDA};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInitMakeFunction(&fixture, ops[i], 1, 1, 0);
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack underflow") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);

    msVmFixtureInitMakeFunction(&fixture, ops[i], 0, 0, 0);
    fixture.builder.proto.stackSize = 0;
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack overflow") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, scriptFunctionCallReturns42) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsProtoBuilder addBuilder;
  msVmTestCallProtoBuilderInit(fixture.L, &addBuilder, 2);
  addBuilder.proto.paramCount = 2;
  addBuilder.proto.localCount = 2;
  MS_ASSERT_EQ(0, msProtoEmitABC(&addBuilder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&addBuilder, MS_OP_LOAD_LOCAL, 1, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&addBuilder, MS_OP_ADD, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&addBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* addProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&addBuilder, &addProto));
  struct MsObject* addFunction = msNewFunction(fixture.L, addProto);
  MS_ASSERT_TRUE(addFunction != NULL);

  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, addFunction));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 20)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 22)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 2, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msProtoFree(addProto);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, nestedScriptCallsGrowFrameArray) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  enum { levelCount = 9 };
  struct MsProtoBuilder builders[levelCount];
  struct MsProto* protos[levelCount];
  for (int i = 0; i < levelCount; ++i) {
    msVmTestCallProtoBuilderInit(fixture.L, &builders[i], 2);
    protos[i] = NULL;
  }

  struct MsObject* nextFunction = NULL;
  for (int i = levelCount - 1; i >= 0; --i) {
    if (i == levelCount - 1) {
      MS_ASSERT_EQ(0, msProtoAddConst(&builders[i], msVmFixtureTestInt(&fixture, 42)));
      MS_ASSERT_EQ(0, msProtoEmitABC(&builders[i], MS_OP_LOAD_CONST, 0, 0));
    } else {
      MS_ASSERT_EQ(0, msProtoAddConst(&builders[i], nextFunction));
      MS_ASSERT_EQ(0, msProtoEmitABC(&builders[i], MS_OP_LOAD_CONST, 0, 0));
      MS_ASSERT_EQ(1, msProtoEmitABC(&builders[i], MS_OP_CALL, 0, 0));
    }
    int returnPc = i == levelCount - 1 ? 1 : 2;
    MS_ASSERT_EQ(returnPc, msProtoEmitABC(&builders[i], MS_OP_RETURN, 0, 0));
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&builders[i], &protos[i]));
    nextFunction = msNewFunction(fixture.L, protos[i]);
    MS_ASSERT_TRUE(nextFunction != NULL);
  }

  fixture.builder.proto.stackSize = 2;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, nextFunction));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_TRUE(fixture.co.framesCap >= levelCount + 1);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  for (int i = 0; i < levelCount; ++i) {
    msProtoFree(protos[i]);
  }
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, cFunctionCallReturnsAndPropagatesErrors) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* function = msNewCFunction(fixture.L,
      msStringFromCStr(&fixture.L->heap, "addOne"), msVmTestCAddOne);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, function));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 41)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 1, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  function = msNewCFunction(fixture.L,
      msStringFromCStr(&fixture.L->heap, "addOne"), msVmTestCAddOne);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, function));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 23);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(fixture.L));
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "test.ms:23: TypeError: expected one int"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmTestCallApiGCAddOne(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(1, argc);
  if (argc != 1 || argv == NULL || argv[0] == NULL) {
    msRaiseTypeError(L, "expected one int");
    return NULL;
  }
  msGCCollect(L);
  return msNewInt(L, msIntWordValue(argv[0]) + 1);
}

static void msVmTestAssertPublicCallRejected(MsState* L, struct MsObject* callable,
    int64_t argc, struct MsObject** argv, size_t rootDepth) {
  MS_ASSERT_TRUE(msCallObject(L, callable, argc, argv) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  msStateClearError(L);
}

MS_TEST(vm, publicCallRootsArgumentsAndRestoresDepth) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* validation = msNewCFunction(L,
      msStringFromCStr(&L->heap, "validation"), msVmTestCAddOne);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, validation));
  struct MsObject* argument = msNewInt(L, 41);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, argument));
  struct MsObject* function = msNewCFunction(L,
      msStringFromCStr(&L->heap, "collectingAddOne"), msVmTestCallApiGCAddOne);
  msVmRootPop(L);

  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = msCallObject(L, function, 1, &argument);
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(42, msIntWordValue(result));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, result));

  MS_ASSERT_TRUE(msCallObject(NULL, validation, 0, NULL) == NULL);
  MS_ASSERT_EQ(rootDepth + 1, L->gc.rootCount);
  rootDepth = L->gc.rootCount;
  msVmTestAssertPublicCallRejected(L, NULL, 0, NULL, rootDepth);
  msVmTestAssertPublicCallRejected(L, validation, -1, NULL, rootDepth);
  msVmTestAssertPublicCallRejected(L, validation, (int64_t)INT_MAX + 1, NULL, rootDepth);
  msVmTestAssertPublicCallRejected(L, validation, 1, NULL, rootDepth);
  struct MsObject* nullArgument[] = {NULL};
  msVmTestAssertPublicCallRejected(L, validation, 1, nullArgument, rootDepth);
  msVmTestAssertPublicCallRejected(L, validation, 0, NULL, rootDepth);

  struct MsObject* nonCallable = msNewInt(L, 1);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, nonCallable));
  rootDepth = L->gc.rootCount;
  msVmTestAssertPublicCallRejected(L, nonCallable, 0, NULL, rootDepth);
  MS_ASSERT_TRUE(msCallMethod(L, nonCallable, "missing", 0, NULL) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  msStateClearError(L);

  msVmRootPop(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmTestCloseState(L);
}

MS_TEST(vm, publicMethodRestoresRootDepth) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "class Counter {\n"
      "    func increment(self) {\n"
      "        return 42\n"
      "    }\n"
      "}\n"
      "counter := Counter()\n"));
  struct MsObject* counter = msGetGlobal(L, "counter");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = msCallMethod(L, counter, "increment", 0, NULL);
  MS_ASSERT_TRUE(result != NULL);
  MS_ASSERT_EQ(42, msIntWordValue(result));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, result));
  MS_ASSERT_TRUE(msCallMethod(L, counter, "missing", 0, NULL) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  MS_ASSERT_EQ(rootDepth + 1, L->gc.rootCount);
  msStateClearError(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmTestCloseState(L);
}

MS_TEST(vm, publicMethodRootsArgumentsDuringLookup) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "class Counter {\n"
      "    func increment(self, value) {\n"
      "        return value + 1\n"
      "    }\n"
      "}\n"
      "counter := Counter()\n"));
  struct MsObject* counter = msGetGlobal(L, "counter");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
  struct MsObject* argument = msNewInt(L, 5000);
  MS_ASSERT_TRUE(argument != NULL);
  size_t rootDepth = L->gc.rootCount;
  uint64_t collections = L->gc.collectCount;
  L->gc.thresholdBytes = L->gc.allocBytes;

  struct MsObject* result = msCallMethod(L, counter, "increment", 1, &argument);
  MS_ASSERT_TRUE(L->gc.collectCount > collections);
  MS_ASSERT_TRUE(result != NULL);
  if (result != NULL) {
    MS_ASSERT_EQ(5001, msIntWordValue(result));
  }
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  if (result != NULL) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, result));
    msVmRootPop(L);
  }
  msVmRootPop(L);
  msVmTestCloseState(L);
}

static void msVmTestAssertPublicCallDepth(MsState* L, int frameCount, int stackTop, size_t rootDepth) {
  MS_ASSERT_EQ(frameCount, L->main.frameCount);
  MS_ASSERT_EQ(stackTop, L->main.stackTop);
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
}

MS_TEST(vm, publicCallErrorsRestoreDepthAndRecover) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "func fail() {\n"
      "    assert(false)\n"
      "}\n"
      "func succeed() {\n"
      "    return 42\n"
      "}\n"
      "class Counter {\n"
      "    func fail(self) {\n"
      "        assert(false)\n"
      "    }\n"
      "    func increment(self) {\n"
      "        return 42\n"
      "    }\n"
      "}\n"
      "counter := Counter()\n"));
  struct MsObject* fail = msGetGlobal(L, "fail");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, fail));
  struct MsObject* succeed = msGetGlobal(L, "succeed");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, succeed));
  struct MsObject* counter = msGetGlobal(L, "counter");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
  struct MsObject* validation = msNewCFunction(L,
      msStringFromCStr(&L->heap, "validation"), msVmTestCAddOne);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, validation));

  int entryFrames = L->main.frameCount;
  int entryTop = L->main.stackTop;
  size_t rootDepth = L->gc.rootCount;
  MS_ASSERT_TRUE(msCallObject(L, fail, 0, NULL) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  msVmTestAssertPublicCallDepth(L, entryFrames, entryTop, rootDepth);
  msStateClearError(L);

  entryFrames = L->main.frameCount;
  entryTop = L->main.stackTop;
  MS_ASSERT_TRUE(msCallMethod(L, counter, "fail", 0, NULL) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  msVmTestAssertPublicCallDepth(L, entryFrames, entryTop, rootDepth);
  msStateClearError(L);

  entryFrames = L->main.frameCount;
  entryTop = L->main.stackTop;
  MS_ASSERT_TRUE(msCallObject(L, validation, 0, NULL) == NULL);
  MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
  msVmTestAssertPublicCallDepth(L, entryFrames, entryTop, rootDepth);
  msStateClearError(L);

  struct MsObject* directResult = msCallObject(L, succeed, 0, NULL);
  MS_ASSERT_TRUE(directResult != NULL);
  if (directResult != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(directResult));
  }
  msVmTestAssertPublicCallDepth(L, entryFrames, entryTop, rootDepth);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, directResult));
  ++rootDepth;

  struct MsObject* boundResult = msCallMethod(L, counter, "increment", 0, NULL);
  MS_ASSERT_TRUE(boundResult != NULL);
  if (boundResult != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(boundResult));
  }
  msVmTestAssertPublicCallDepth(L, entryFrames, entryTop, rootDepth);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, boundResult));

  msVmRootPop(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmRootPop(L);
  msVmTestCloseState(L);
}

static const char msVmTestDirectAttrName[] = "attributeNameThatIsDefinitelyLongerThanInternLimit";
static const char msVmTestDirectSetAttrName[] = "replacementAttributeNameThatIsDefinitelyLongerThanInternLimit";
static const char msVmTestDirectMethodName[] = "methodNameThatIsDefinitelyLongerThanInternLimit";

static struct MsObject* msVmTestDirectAttrInstance(MsState* L) {
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "class Counter {\n"
      "    func __init__(self) {\n"
      "        self.value = 41\n"
      "        self.attributeNameThatIsDefinitelyLongerThanInternLimit = 77\n"
      "    }\n"
      "    func methodNameThatIsDefinitelyLongerThanInternLimit(self) {\n"
      "        return self.value + 1\n"
      "    }\n"
      "}\n"
      "counter := Counter()\n"));
  struct MsObject* instance = msGetGlobal(L, "counter");
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, instance));
  msSetGlobal(L, "counter", msNewNil(L));
  msSetGlobal(L, "Counter", msNewNil(L));
  return instance;
}

MS_TEST(vm, publicGetAttrRootsGraphDuringBoundMethodCreation) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* counter = msVmTestDirectAttrInstance(L);
  msVmRootPop(L);
  size_t rootDepth = L->gc.rootCount;
  uint64_t collections = L->gc.collectCount;
  L->gc.thresholdBytes = L->gc.allocBytes + 1;

  struct MsObject* bound = msGetAttr(L, counter, msVmTestDirectMethodName);
  MS_ASSERT_TRUE(L->gc.collectCount > collections);
  MS_ASSERT_TRUE(bound != NULL);
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  if (bound != NULL) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, bound));
    struct MsObject* result = msCallObject(L, bound, 0, NULL);
    MS_ASSERT_TRUE(result != NULL);
    if (result != NULL) {
      MS_ASSERT_EQ(42, msIntWordValue(result));
    }
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, result));
    msVmRootPop(L);
    msVmRootPop(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, publicSetAttrRootsReceiverAndValue) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* counter = msVmTestDirectAttrInstance(L);
  struct MsObject* value = msNewInt(L, 5000);
  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, value));
  msVmRootPop(L);
  msVmRootPop(L);
  size_t rootDepth = L->gc.rootCount;
  uint64_t collections = L->gc.collectCount;
  L->gc.thresholdBytes = L->gc.allocBytes;

  msSetAttr(L, counter, msVmTestDirectSetAttrName, value);
  MS_ASSERT_TRUE(L->gc.collectCount > collections);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  if (!msErrorOccurred(L)) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
    msGCCollect(L);
    struct MsObject* stored = msGetAttr(L, counter, msVmTestDirectSetAttrName);
    MS_ASSERT_TRUE(stored == value);
    if (stored != NULL) {
      MS_ASSERT_EQ(5000, msIntWordValue(stored));
    }
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, stored));
    msVmRootPop(L);
    msVmRootPop(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, publicHasAttrRootsReceiverDuringNameAllocation) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* counter = msVmTestDirectAttrInstance(L);
  msVmRootPop(L);
  size_t rootDepth = L->gc.rootCount;
  uint64_t collections = L->gc.collectCount;
  L->gc.thresholdBytes = L->gc.allocBytes;

  bool found = msHasAttr(L, counter, msVmTestDirectAttrName);
  MS_ASSERT_TRUE(L->gc.collectCount > collections);
  MS_ASSERT_TRUE(found);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  if (found) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
    msGCCollect(L);
    struct MsObject* stored = msGetAttr(L, counter, msVmTestDirectAttrName);
    MS_ASSERT_TRUE(stored != NULL);
    if (stored != NULL) {
      MS_ASSERT_EQ(77, msIntWordValue(stored));
    }
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, stored));
    msVmRootPop(L);
    msVmRootPop(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, publicDelAttrRootsReceiverDuringNameAllocation) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* counter = msVmTestDirectAttrInstance(L);
  msVmRootPop(L);
  size_t rootDepth = L->gc.rootCount;
  uint64_t collections = L->gc.collectCount;
  L->gc.thresholdBytes = L->gc.allocBytes;

  msDelAttr(L, counter, msVmTestDirectAttrName);
  MS_ASSERT_TRUE(L->gc.collectCount > collections);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
  if (!msErrorOccurred(L)) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, counter));
    msGCCollect(L);
    MS_ASSERT_TRUE(!msHasAttr(L, counter, msVmTestDirectAttrName));
    MS_ASSERT_TRUE(!msErrorOccurred(L));
    msVmRootPop(L);
  }
  msVmTestCloseState(L);
}

MS_TEST(vm, keywordCallBindsScriptFunction) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsProtoBuilder addBuilder;
  msVmTestCallProtoBuilderInit(fixture.L, &addBuilder, 2);
  addBuilder.proto.name = msStringFromCStr(&fixture.L->heap, "add");
  addBuilder.proto.paramCount = 2;
  addBuilder.proto.localCount = 2;
  addBuilder.proto.defaultCount = 1;
  addBuilder.proto.paramNames = msAlloc(2 * sizeof(*addBuilder.proto.paramNames));
  MS_ASSERT_TRUE(addBuilder.proto.paramNames != NULL);
  addBuilder.proto.paramNames[0] = msStringFromCStr(&fixture.L->heap, "first");
  addBuilder.proto.paramNames[1] = msStringFromCStr(&fixture.L->heap, "second");
  MS_ASSERT_EQ(0, msProtoEmitABC(&addBuilder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&addBuilder, MS_OP_LOAD_LOCAL, 1, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&addBuilder, MS_OP_ADD, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&addBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* addProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&addBuilder, &addProto));
  struct MsObject* addFunction = msNewFunction(fixture.L, addProto);
  struct MsObject** defaults = msAlloc(sizeof(*defaults));
  MS_ASSERT_TRUE(defaults != NULL);
  defaults[0] = msVmFixtureTestInt(&fixture, 99);
  msFunctionAttachDefaults((struct MsFunction*)addFunction, defaults, 1);

  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, addFunction));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 20)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 22)));
  struct MsObject* namesObject = msNewList(fixture.L, 1);
  struct MsList* names = (struct MsList*)namesObject;
  MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, names,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "second")));
  MS_ASSERT_EQ(3, msProtoAddConst(&fixture.builder, namesObject));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_CALL_KW, 1, 3));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msProtoFree(addProto);
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmTestCKeywordArgv(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(2, L->cKeywordCount);
  MS_ASSERT_EQ(6, argc);
  if (argc != 6 || L->cKeywordCount != 2) {
    msRaiseRuntimeError(L, "invalid keyword argv shape");
    return NULL;
  }
  MS_ASSERT_EQ(10, msIntWordValue(argv[0]));
  MS_ASSERT_EQ(20, msIntWordValue(argv[1]));
  MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)argv[2]), "first"));
  MS_ASSERT_EQ(30, msIntWordValue(argv[3]));
  MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)argv[4]), "second"));
  MS_ASSERT_EQ(40, msIntWordValue(argv[5]));
  return msNewInt(L, 42);
}

static struct MsObject* msVmTestCKeywordError(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(2, L->cKeywordCount);
  MS_ASSERT_EQ(6, argc);
  (void)argv;
  msRaiseTypeError(L, "keyword callback failure");
  return NULL;
}

static void msVmFixtureInitCKeywordCall(struct MsVmFixture* fixture, MsCFunction callback) {
  msVmFixtureInit(fixture);
  struct MsObject* function = msNewCFunction(fixture->L,
      msStringFromCStr(&fixture->L->heap, "keywordTarget"), callback);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture->builder, function));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  const int64_t values[] = {10, 20, 30, 40};
  for (int i = 0; i < 4; ++i) {
    MS_ASSERT_EQ(i + 1, msProtoAddConst(&fixture->builder, msVmFixtureTestInt(fixture, values[i])));
    MS_ASSERT_EQ(i + 1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)(i + 1)));
  }
  struct MsObject* namesObject = msNewList(fixture->L, 2);
  struct MsList* names = (struct MsList*)namesObject;
  MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture->L, names,
      (struct MsObject*)msStringFromCStr(&fixture->L->heap, "first")));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture->L, names,
      (struct MsObject*)msStringFromCStr(&fixture->L->heap, "second")));
  MS_ASSERT_EQ(5, msProtoAddConst(&fixture->builder, namesObject));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture->builder, MS_OP_CALL_KW, 2, 5));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
}

MS_TEST(vm, cKeywordCallArgvAndCountRestore) {
  struct MsVmFixture fixture;
  msVmFixtureInitCKeywordCall(&fixture, msVmTestCKeywordArgv);
  fixture.L->cKeywordCount = 7;
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(7, fixture.L->cKeywordCount);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  msVmFixtureDestroy(&fixture);

  msVmFixtureInitCKeywordCall(&fixture, msVmTestCKeywordError);
  fixture.L->cKeywordCount = 11;
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(11, fixture.L->cKeywordCount);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "keyword callback failure") != NULL);
  msVmFixtureDestroy(&fixture);
}

static void msVmFixtureInitCTailKeywordCall(struct MsVmFixture* fixture, MsCFunction callback) {
  msVmFixtureInitCKeywordCall(fixture, callback);
  fixture->builder.proto.code[5] = msOpEncodeABC(MS_OP_TAIL_CALL, 2, 6);
}

MS_TEST(vm, cTailCallReturnsAndRestoresKeywordCount) {
  struct MsVmFixture fixture;
  msVmFixtureInitCTailKeywordCall(&fixture, msVmTestCKeywordArgv);
  fixture.L->cKeywordCount = 7;
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(7, fixture.L->cKeywordCount);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInitCTailKeywordCall(&fixture, msVmTestCKeywordError);
  fixture.L->cKeywordCount = 11;
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(11, fixture.L->cKeywordCount);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "keyword callback failure") != NULL);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, cKeywordCallArgvOomRestores) {
  bool sawSuccess = false;
  for (int64_t failAfter = 0; failAfter < 16 && !sawSuccess; ++failAfter) {
    struct MsVmFixture fixture;
    msVmFixtureInitCKeywordCall(&fixture, msVmTestCKeywordArgv);
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));
    fixture.L->cKeywordCount = 5;
    msMemSetFailAfter(failAfter);
    fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(5, fixture.L->cKeywordCount);
    MS_ASSERT_TRUE(fixture.status == MS_OK || fixture.status == MS_ERROR_OOM);
    if (fixture.status == MS_OK) {
      sawSuccess = true;
    }
    msVmFixtureDestroy(&fixture);
  }
  MS_ASSERT_TRUE(sawSuccess);
}

static struct MsObject* msVmTestCInspectCall(MsState* L, int64_t argc, struct MsObject** argv) {
  if (L->cKeywordCount == 0) {
    MS_ASSERT_EQ(1, argc);
    if (argc != 1) {
      msRaiseRuntimeError(L, "ordinary call did not clear keyword count");
      return NULL;
    }
  } else {
    MS_ASSERT_EQ(1, L->cKeywordCount);
    MS_ASSERT_EQ(3, argc);
    if (argc != 3 || L->cKeywordCount != 1) {
      msRaiseRuntimeError(L, "invalid nested keyword call");
      return NULL;
    }
    MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)argv[1]), "value"));
    MS_ASSERT_EQ(42, msIntWordValue(argv[2]));
  }
  return msNewInt(L, msIntWordValue(argv[0]) + 1);
}

static MsResult msVmTestRunNestedCCall(MsState* L, bool withKeywords, struct MsObject** out) {
  struct MsProtoBuilder builder;
  msVmTestCallProtoBuilderInit(L, &builder, 4);
  struct MsObject* function = msNewCFunction(L,
      msStringFromCStr(&L->heap, "inspect"), msVmTestCInspectCall);
  MS_ASSERT_EQ(0, msProtoAddConst(&builder, function));
  MS_ASSERT_EQ(1, msProtoAddConst(&builder, msNewInt(L, 41)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 1));
  if (withKeywords) {
    MS_ASSERT_EQ(2, msProtoAddConst(&builder, msNewInt(L, 42)));
    struct MsObject* namesObject = msNewList(L, 1);
    MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)namesObject,
        (struct MsObject*)msStringFromCStr(&L->heap, "value")));
    MS_ASSERT_EQ(3, msProtoAddConst(&builder, namesObject));
    MS_ASSERT_EQ(2, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 2));
    MS_ASSERT_EQ(3, msProtoEmitABC(&builder, MS_OP_CALL_KW, 1, 3));
    MS_ASSERT_EQ(4, msProtoEmitABC(&builder, MS_OP_RETURN, 0, 0));
  } else {
    MS_ASSERT_EQ(2, msProtoEmitABC(&builder, MS_OP_CALL, 1, 0));
    MS_ASSERT_EQ(3, msProtoEmitABC(&builder, MS_OP_RETURN, 0, 0));
  }
  struct MsProto* proto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&builder, &proto));
  struct MsCoroutine co;
  msCoroutineInit(&co);
  MsResult result = msCallProto(L, &co, proto, 0, NULL, out);
  msCoroutineDestroy(&co);
  msProtoFree(proto);
  return result;
}

static struct MsObject* msVmTestCNestedKeywords(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(1, L->cKeywordCount);
  MS_ASSERT_EQ(3, argc);
  (void)argv;
  struct MsObject* ordinaryResult = NULL;
  if (msVmTestRunNestedCCall(L, false, &ordinaryResult) != MS_OK) {
    return NULL;
  }
  MS_ASSERT_EQ(1, L->cKeywordCount);
  MS_ASSERT_EQ(42, msIntWordValue(ordinaryResult));
  struct MsObject* keywordResult = NULL;
  if (msVmTestRunNestedCCall(L, true, &keywordResult) != MS_OK) {
    return NULL;
  }
  MS_ASSERT_EQ(1, L->cKeywordCount);
  return keywordResult;
}

MS_TEST(vm, nestedCCallsRestoreKeywordCount) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProtoBuilder builder;
  msVmTestCallProtoBuilderInit(L, &builder, 4);
  struct MsObject* function = msNewCFunction(L,
      msStringFromCStr(&L->heap, "outer"), msVmTestCNestedKeywords);
  MS_ASSERT_EQ(0, msProtoAddConst(&builder, function));
  MS_ASSERT_EQ(1, msProtoAddConst(&builder, msNewInt(L, 1)));
  MS_ASSERT_EQ(2, msProtoAddConst(&builder, msNewInt(L, 2)));
  struct MsObject* namesObject = msNewList(L, 1);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)namesObject,
      (struct MsObject*)msStringFromCStr(&L->heap, "value")));
  MS_ASSERT_EQ(3, msProtoAddConst(&builder, namesObject));
  MS_ASSERT_EQ(0, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&builder, MS_OP_CALL_KW, 1, 3));
  MS_ASSERT_EQ(4, msProtoEmitABC(&builder, MS_OP_RETURN, 0, 0));
  struct MsProto* proto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&builder, &proto));
  struct MsCoroutine co;
  msCoroutineInit(&co);
  L->cKeywordCount = 13;
  struct MsObject* result = NULL;
  MsResult status = msCallProto(L, &co, proto, 0, NULL, &result);
  MS_ASSERT_EQ(MS_OK, status);
  MS_ASSERT_EQ(13, L->cKeywordCount);
  MS_ASSERT_TRUE(result != NULL);
  if (result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(result));
  }
  msCoroutineDestroy(&co);
  msProtoFree(proto);
  msVmTestCloseState(L);
}

struct MsVmReentryContext {
  struct MsCoroutine* co;
  struct MsProto* nestedProto;
  struct MsObject** expected;
  int expectedCount;
  bool withKeywords;
};

static struct MsObject* msVmTestCReentrySink(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(56, argc);
  MS_ASSERT_EQ(8, L->cKeywordCount);
  (void)argv;
  return msNewNil(L);
}

static struct MsProto* msVmTestReentryNestedProto(MsState* L, struct MsProto** childOut) {
  struct MsProtoBuilder childBuilder;
  msVmTestCallProtoBuilderInit(L, &childBuilder, 32);
  childBuilder.proto.localCount = 32;
  MS_ASSERT_EQ(0, msProtoEmitABC(&childBuilder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&childBuilder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&childBuilder, childOut));

  struct MsProtoBuilder builder;
  msVmTestCallProtoBuilderInit(L, &builder, 128);
  struct MsObject* childFunction = msNewFunction(L, *childOut);
  struct MsObject* sink = msNewCFunction(L,
      msStringFromCStr(&L->heap, "sink"), msVmTestCReentrySink);
  MS_ASSERT_EQ(0, msProtoAddConst(&builder, childFunction));
  MS_ASSERT_EQ(1, msProtoAddConst(&builder, sink));
  struct MsObject* namesObject = msNewList(L, 8);
  for (int i = 0; i < 8; ++i) {
    char name[16];
    snprintf(name, sizeof(name), "key%d", i);
    MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)namesObject,
        (struct MsObject*)msStringFromCStr(&L->heap, name)));
  }
  MS_ASSERT_EQ(2, msProtoAddConst(&builder, namesObject));
  for (int i = 0; i < 48; ++i) {
    MS_ASSERT_EQ(i + 3, msProtoAddConst(&builder, msNewInt(L, 1000 + i)));
  }
  MS_ASSERT_EQ(0, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, 1));
  for (int i = 0; i < 48; ++i) {
    MS_ASSERT_EQ(i + 3, msProtoEmitABC(&builder, MS_OP_LOAD_CONST, 0, (uint16_t)(i + 3)));
  }
  MS_ASSERT_EQ(51, msProtoEmitABC(&builder, MS_OP_CALL_KW, 40, 2));
  MS_ASSERT_EQ(52, msProtoEmitABC(&builder, MS_OP_RETURN, 0, 0));
  struct MsProto* proto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&builder, &proto));
  return proto;
}

static void msVmTestAssertReentryArgv(const struct MsVmReentryContext* context,
    int64_t argc, struct MsObject** argv) {
  MS_ASSERT_EQ(context->expectedCount, argc);
  MS_ASSERT_TRUE(argv != NULL);
  if (argc != context->expectedCount || argv == NULL) {
    return;
  }
  for (int i = 0; i < context->expectedCount; ++i) {
    MS_ASSERT_TRUE(argv[i] == context->expected[i]);
  }
}

static struct MsObject* msVmTestCReentrantOuter(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_ASSERT_TRUE(argc >= 1);
  if (argc < 1) {
    return NULL;
  }
  struct MsVmReentryContext* context =
      (struct MsVmReentryContext*)(intptr_t)msIntWordValue(argv[0]);
  MS_ASSERT_EQ(context->withKeywords ? 3 : 0, L->cKeywordCount);
  msVmTestAssertReentryArgv(context, argc, argv);
  void* guard = msAlloc(512);
  MS_ASSERT_TRUE(guard != NULL);
  struct MsObject* nestedResult = NULL;
  MsResult status = msCallProto(L, context->co, context->nestedProto, 0, NULL, &nestedResult);
  msFree(guard);
  MS_ASSERT_EQ(MS_OK, status);
  if (status != MS_OK) {
    return NULL;
  }
  MS_ASSERT_TRUE(nestedResult == msNewNil(L));
  MS_ASSERT_EQ(context->withKeywords ? 3 : 0, L->cKeywordCount);
  msVmTestAssertReentryArgv(context, argc, argv);
  return msNewInt(L, 77);
}

MS_TEST(vm, cCallsKeepArgvStableAcrossSameCoroutineReentry) {
  for (int mode = 0; mode < 2; ++mode) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    struct MsProto* childProto = NULL;
    struct MsVmReentryContext context;
    memset(&context, 0, sizeof(context));
    context.co = &fixture.co;
    context.withKeywords = mode == 1;
    context.nestedProto = msVmTestReentryNestedProto(fixture.L, &childProto);
    struct MsObject* outer = msNewCFunction(fixture.L,
        msStringFromCStr(&fixture.L->heap, "outer"), msVmTestCReentrantOuter);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, outer));
    struct MsObject* contextValue = msNewInt(fixture.L, (int64_t)(intptr_t)&context);
    struct MsObject* first = msVmFixtureTestInt(&fixture, 11);
    struct MsObject* second = msVmFixtureTestInt(&fixture, 22);
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, contextValue));
    MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, first));
    MS_ASSERT_EQ(3, msProtoAddConst(&fixture.builder, second));
    struct MsObject* expected[9] = {contextValue, first, second};
    context.expected = expected;
    context.expectedCount = 3;
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 3));
    if (context.withKeywords) {
      struct MsObject* namesObject = msNewList(fixture.L, 3);
      struct MsList* names = (struct MsList*)namesObject;
      const char* nameText[] = {"alpha", "beta", "gamma"};
      for (int i = 0; i < 3; ++i) {
        MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, names,
            (struct MsObject*)msStringFromCStr(&fixture.L->heap, nameText[i])));
        struct MsObject* value = msVmFixtureTestInt(&fixture, 33 + 11 * i);
        MS_ASSERT_EQ(i + 4, msProtoAddConst(&fixture.builder, value));
        MS_ASSERT_EQ(i + 4, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, (uint16_t)(i + 4)));
        expected[3 + 2 * i] = names->items[i];
        expected[4 + 2 * i] = value;
      }
      MS_ASSERT_EQ(7, msProtoAddConst(&fixture.builder, namesObject));
      context.expectedCount = 9;
      MS_ASSERT_EQ(7, msProtoEmitABC(&fixture.builder, MS_OP_CALL_KW, 3, 7));
      MS_ASSERT_EQ(8, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    } else {
      MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 3, 0));
      MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    }
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(77, msIntWordValue(fixture.result));
    }
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msProtoFree(childProto);
    msProtoFree(context.nestedProto);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, keywordCallDictStorageOomRestores) {
  const int64_t failurePoints[] = {6, 7};
  for (int i = 0; i < 2; ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    struct MsProtoBuilder childBuilder;
    msVmTestCallProtoBuilderInit(fixture.L, &childBuilder, 1);
    childBuilder.proto.localCount = 1;
    childBuilder.proto.hasKwArgs = true;
    MS_ASSERT_EQ(0, msProtoEmitABC(&childBuilder, MS_OP_LOAD_NIL, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&childBuilder, MS_OP_RETURN, 0, 0));
    struct MsProto* childProto = NULL;
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&childBuilder, &childProto));
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewFunction(fixture.L, childProto)));
    struct MsObject* first = msVmFixtureTestInt(&fixture, 10);
    struct MsObject* second = msVmFixtureTestInt(&fixture, 20);
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, first));
    MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, second));
    struct MsObject* namesObject = msNewList(fixture.L, 2);
    struct MsList* names = (struct MsList*)namesObject;
    MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, names,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "first")));
    MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, names,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "second")));
    MS_ASSERT_EQ(3, msProtoAddConst(&fixture.builder, namesObject));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_CALL_KW, 0, 3));
    MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));

    msMemSetFailAfter(failurePoints[i]);
    fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
    msMemSetFailAfter(-1);
    if (i == 0) {
      MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      MS_ASSERT_TRUE(fixture.co.scratch != NULL);
      if (fixture.co.scratch != NULL) {
        struct MsDict* dict = (struct MsDict*)fixture.co.scratch[0];
        MS_ASSERT_TRUE(dict != NULL);
        if (dict != NULL) {
          MS_ASSERT_EQ(0, msDictLen(dict));
          MS_ASSERT_TRUE(dict->entries == NULL);
          MS_ASSERT_TRUE(dict->indices == NULL);
        }
      }
    } else {
      MS_ASSERT_EQ(MS_OK, fixture.status);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(1, fixture.co.stackTop);
    }
    msProtoFree(childProto);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, keywordAndTailCallsRejectMalformedTablesAndUnderflow) {
  const char* expected[] = {
    "invalid keyword name table", "invalid keyword argument name", "invalid call stack"
  };
  const MsOpCode ops[] = {MS_OP_CALL_KW, MS_OP_TAIL_CALL};
  for (size_t opIndex = 0; opIndex < sizeof(ops) / sizeof(ops[0]); ++opIndex) {
    for (int kind = 0; kind < 3; ++kind) {
      struct MsVmFixture fixture;
      msVmFixtureInit(&fixture);
      struct MsObject* function = msNewCFunction(fixture.L,
          msStringFromCStr(&fixture.L->heap, "target"), msVmTestCAddOne);
      MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, function));
      MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
      struct MsObject* namesObject = NULL;
      if (kind == 0) {
        namesObject = msVmFixtureTestInt(&fixture, 0);
      } else {
        namesObject = msNewList(fixture.L, kind == 2 ? 2 : 1);
        if (kind == 1) {
          MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, (struct MsList*)namesObject,
              msVmFixtureTestInt(&fixture, 0)));
        } else {
          MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, (struct MsList*)namesObject,
              (struct MsObject*)msStringFromCStr(&fixture.L->heap, "first")));
          MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, (struct MsList*)namesObject,
              (struct MsObject*)msStringFromCStr(&fixture.L->heap, "second")));
        }
      }
      MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, namesObject));
      MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
      MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
      msProtoSetLine(&fixture.builder, 27);
      uint16_t encodedNamesIndex = ops[opIndex] == MS_OP_TAIL_CALL ? 3 : 2;
      MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, ops[opIndex], 0, encodedNamesIndex));
      MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
      msVmFixtureRun(&fixture);
      MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
      MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), expected[kind]) != NULL);
      MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "test.ms:27") != NULL);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      msVmFixtureDestroy(&fixture);
    }
  }
}

MS_TEST(vm, callValidationReportsLocationAndRestores) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsProtoBuilder identityBuilder;
  msVmTestCallProtoBuilderInit(fixture.L, &identityBuilder, 1);
  identityBuilder.proto.name = msStringFromCStr(&fixture.L->heap, "add");
  identityBuilder.proto.paramCount = 1;
  identityBuilder.proto.localCount = 1;
  identityBuilder.proto.paramNames = msAlloc(sizeof(*identityBuilder.proto.paramNames));
  MS_ASSERT_TRUE(identityBuilder.proto.paramNames != NULL);
  identityBuilder.proto.paramNames[0] = msStringFromCStr(&fixture.L->heap, "first");
  MS_ASSERT_EQ(0, msProtoEmitABC(&identityBuilder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&identityBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* identityProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&identityBuilder, &identityProto));
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewFunction(fixture.L, identityProto)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 19);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(msExceptionIsA(fixture.L, fixture.L->error,
      msExceptionTypeOf(fixture.L, MS_EXC_TYPE_ERROR)));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L),
      "TypeError: add() missing required positional argument 'first'") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);

  msStateClearError(fixture.L);
  struct MsObject* args[] = {msVmFixtureTestInt(&fixture, 1)};
  fixture.result = msNewNil(fixture.L);
  fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 1, args, &fixture.result);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L),
      "TypeError: <test>() takes at most 0 positional argument(s) (1 given)"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msProtoFree(identityProto);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 99)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 29);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "test.ms:29: TypeError: 'int' object is not callable"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  msProtoSetLine(&fixture.builder, 31);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 1, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "test.ms:31: invalid call stack"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, callRejectsUnsupportedFunctionKinds) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsProtoBuilder childBuilder;
  msVmTestCallProtoBuilderInit(fixture.L, &childBuilder, 1);
  childBuilder.proto.localCount = 1;
  childBuilder.proto.isAsync = true;
  MS_ASSERT_EQ(0, msProtoEmitABC(&childBuilder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&childBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* childProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&childBuilder, &childProto));
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewFunction(fixture.L, childProto)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 15);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L),
      "test.ms:15: RuntimeError: async call requires the scheduler (v0.3)"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msProtoFree(childProto);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, multiReturnBuildsList) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 3)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 4)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_LIST, 2, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(fixture.result));
    struct MsList* values = (struct MsList*)fixture.result;
    MS_ASSERT_EQ(2, msListLen(values));
    if (msListLen(values) == 2) {
      MS_ASSERT_EQ(3, msIntWordValue(values->items[0]));
      MS_ASSERT_EQ(4, msIntWordValue(values->items[1]));
    }
  }
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, indexOperationsRejectInvalidOperandsAndRestore) {
  const MsOpCode ops[] = {MS_OP_INDEX, MS_OP_SET_INDEX, MS_OP_DEL_INDEX};
  const char* expected[] = {
    "evaluation stack underflow", "list operation requires a list target", "list indices must be int"
  };
  for (size_t opIndex = 0; opIndex < sizeof(ops) / sizeof(ops[0]); ++opIndex) {
    for (int kind = 0; kind < 3; ++kind) {
      struct MsVmFixture fixture;
      msVmFixtureInit(&fixture);
      MsOpCode op = ops[opIndex];
      int opPc = 0;
      if (kind != 0) {
        struct MsObject* target = kind == 1
            ? msVmFixtureTestInt(&fixture, 42)
            : msNewList(fixture.L, 0);
        struct MsObject* index = kind == 2 ? msNewNil(fixture.L) : msVmFixtureTestInt(&fixture, 0);
        MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, target));
        MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, index));
        MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
        MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
        opPc = 2;
        if (op == MS_OP_SET_INDEX) {
          MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 7)));
          MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
          opPc = 3;
        }
      }
      MS_ASSERT_EQ(opPc, msProtoEmitABC(&fixture.builder, op, 0, 0));
      MS_ASSERT_EQ(opPc + 1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
      msVmFixtureRun(&fixture);
      MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
      MS_ASSERT_TRUE(fixture.result == NULL);
      const char* errorMessage = msStateErrorMessage(fixture.L);
      MS_ASSERT_TRUE(errorMessage != NULL);
      if (errorMessage != NULL) {
        MS_ASSERT_TRUE(strstr(errorMessage, expected[kind]) != NULL);
      }
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      msVmFixtureDestroy(&fixture);
    }
  }
}

static void msVmAssertStringResult(struct MsVmFixture* fixture, const char* expected) {
  MS_ASSERT_EQ(MS_OK, fixture->status);
  MS_ASSERT_TRUE(fixture->result != NULL);
  if (fixture->result == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(fixture->result));
  struct MsString* text = (struct MsString*)fixture->result;
  MS_ASSERT_EQ((long long)strlen(expected), (long long)msStringByteLen(text));
  MS_ASSERT_TRUE(strcmp(msStringData(text), expected) == 0);
}

MS_TEST(vm, sliceMutationErrorsPreserveOom) {
  bool sawOom = false;
  bool sawMismatch = false;
  for (int64_t failAfter = 0; failAfter < 12; ++failAfter) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    struct MsList* target = (struct MsList*)msNewList(fixture.L, 4);
    struct MsList* source = (struct MsList*)msNewList(fixture.L, 1);
    MS_ASSERT_TRUE(target != NULL && source != NULL);
    for (int i = 0; i < 4; ++i) {
      MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, target, msVmFixtureTestInt(&fixture, i)));
    }
    MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, source, msVmFixtureTestInt(&fixture, 9)));
    MS_ASSERT_EQ(MS_OK, msVmRootPush(fixture.L, (struct MsObject*)target));
    MS_ASSERT_EQ(MS_OK, msVmRootPush(fixture.L, (struct MsObject*)source));
    struct MsSliceRange range = {.start = 0, .stop = 4, .step = 2, .length = 2};
    msMemSetFailAfter(failAfter);
    MsResult result = msListSetSlice(fixture.L, target, &range, (struct MsObject*)source);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(msStateErrorResult(fixture.L), result);
    if (result == MS_ERROR_OOM) {
      sawOom = true;
    } else {
      MS_ASSERT_EQ(MS_ERROR_RUNTIME, result);
      const char* message = msStateErrorMessage(fixture.L);
      MS_ASSERT_TRUE(message != NULL);
      if (message != NULL) {
        MS_ASSERT_TRUE(strstr(message, "extended slice of size 2") != NULL);
      }
      sawMismatch = true;
    }
    msVmRootPop(fixture.L);
    msVmRootPop(fixture.L);
    msVmFixtureDestroy(&fixture);
  }
  MS_ASSERT_TRUE(sawOom);
  MS_ASSERT_TRUE(sawMismatch);
}

MS_TEST(vm, sliceReadsListAndString) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  for (int i = 0; i < 4; ++i) {
    MS_ASSERT_EQ(i, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, i)));
    MS_ASSERT_EQ(i, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, (uint16_t)i));
  }
  MS_ASSERT_EQ(4, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, -1)));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_LIST, 4, 0));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(7, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 4));
  MS_ASSERT_EQ(8, msProtoEmitABC(&fixture.builder, MS_OP_SLICE, 0, 0));
  MS_ASSERT_EQ(9, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(fixture.result));
  struct MsList* list = (struct MsList*)fixture.result;
  MS_ASSERT_EQ(4, msListLen(list));
  if (msListLen(list) == 4) {
    for (int i = 0; i < 4; ++i) {
      MS_ASSERT_EQ(3 - i, msIntWordValue(list->items[i]));
    }
  }
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "h\xc3\xa9llo")));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 3)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_SLICE, 0, 0));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  msVmAssertStringResult(&fixture, "\xc3\xa9l");
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, sliceOpcodesRejectUnderflow) {
  const MsOpCode ops[] = {MS_OP_SLICE, MS_OP_SET_SLICE, MS_OP_DEL_SLICE};
  for (size_t i = 0; i < MS_ARRAY_LEN(ops); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, ops[i], 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack underflow") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, formatValueDefaultsAndAppliesSpec) {
  static const char* specs[] = {NULL, "08d", "\xe4\xb8\xad>3"};
  static const char* expected[] = {"42", "00000042", "\xe4\xb8\xad" "42"};
  for (size_t i = 0; i < MS_ARRAY_LEN(specs); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 42)));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    if (specs[i] == NULL) {
      MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
    } else {
      MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder,
          (struct MsObject*)msStringFromCStr(&fixture.L->heap, specs[i])));
      MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    }
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_FORMAT_VALUE, 0, 0));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    msVmAssertStringResult(&fixture, expected[i]);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, formatValueRejectsInvalidSpecAndType) {
  static const char* expected[] = {"invalid format specification", "integer format requires an int or bool"};
  for (size_t i = 0; i < MS_ARRAY_LEN(expected); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    struct MsObject* value = i == 0
        ? msVmFixtureTestInt(&fixture, 42)
        : (struct MsObject*)msStringFromCStr(&fixture.L->heap, "text");
    const char* spec = i == 0 ? "zz" : "d";
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, value));
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, spec)));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_FORMAT_VALUE, 0, 0));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), expected[i]) != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, buildStringConcatenatesInOrderAndSupportsEmpty) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  static const char* parts[] = {"a", "\xe4\xb8\xad", "c"};
  for (size_t i = 0; i < MS_ARRAY_LEN(parts); ++i) {
    MS_ASSERT_EQ((long long)i, msProtoAddConst(&fixture.builder,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, parts[i])));
    MS_ASSERT_EQ((long long)i, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, (uint16_t)i));
  }
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_STRING, 0, 3));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  msVmAssertStringResult(&fixture, "a\xe4\xb8\xad" "c");
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_STRING, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  msVmAssertStringResult(&fixture, "");
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  for (size_t i = 0; i < 2; ++i) {
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "")));
    MS_ASSERT_EQ((long long)i, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  }
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_STRING, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  msVmAssertStringResult(&fixture, "");
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, buildStringRejectsMissingResultSlot) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.stackSize = 0;
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_STRING, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack overflow") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, formatAndBuildStringRecoverAfterUnderflow) {
  const MsOpCode ops[] = {MS_OP_FORMAT_VALUE, MS_OP_BUILD_STRING};
  for (size_t i = 0; i < MS_ARRAY_LEN(ops); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, ops[i], 0, 1));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack underflow") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, buildStringAllocationFailureRestores) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "text")));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_STRING, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));
  msMemSetFailAfter(0);
  fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
  MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, buildContainersRecoverAfterUnderflow) {
  const MsOpCode ops[] = {MS_OP_BUILD_LIST, MS_OP_BUILD_DICT};
  for (size_t opIndex = 0; opIndex < sizeof(ops) / sizeof(ops[0]); ++opIndex) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MsOpCode op = ops[opIndex];
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, op, 1, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "evaluation stack underflow") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);

    msStateClearError(fixture.L);
    msProtoFree(fixture.proto);
    fixture.proto = NULL;
    msProtoBuilderDestroy(&fixture.builder);
    msVmTestCallProtoBuilderInit(fixture.L, &fixture.builder, 8);
    int count = op == MS_OP_BUILD_DICT ? 2 : 1;
    for (int i = 0; i < count; ++i) {
      struct MsObject* value = i == 0 && op == MS_OP_BUILD_DICT
          ? (struct MsObject*)msStringFromCStr(&fixture.L->heap, "key")
          : msVmFixtureTestInt(&fixture, 42);
      MS_ASSERT_EQ(i, msProtoAddConst(&fixture.builder, value));
      MS_ASSERT_EQ(i, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, (uint16_t)i));
    }
    MS_ASSERT_EQ(count, msProtoEmitABC(&fixture.builder, op, 1, 0));
    MS_ASSERT_EQ(count + 1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result != NULL);
    if (fixture.result != NULL) {
      MS_ASSERT_EQ(op == MS_OP_BUILD_DICT ? MS_TYPE_DICT : MS_TYPE_LIST, msObjectTag(fixture.result));
      int64_t length = op == MS_OP_BUILD_DICT
          ? msDictLen((struct MsDict*)fixture.result)
          : msListLen((struct MsList*)fixture.result);
      MS_ASSERT_EQ(1, length);
    }
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, appendExtendsList) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 7)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_BUILD_LIST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_APPEND, 1, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL && msObjectTag(fixture.result) == MS_TYPE_LIST) {
    struct MsList* list = (struct MsList*)fixture.result;
    MS_ASSERT_EQ(1, msListLen(list));
    MS_ASSERT_EQ(7, msIntWordValue(list->items[0]));
  } else {
    MS_ASSERT_TRUE(false);
  }
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, appendUsesDepthTwoTarget) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* list = msNewList(fixture.L, 0);
  struct MsObject* sentinel = msVmFixtureTestInt(&fixture, 99);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, list));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, sentinel));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 7)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_APPEND, 2, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result == sentinel);
  MS_ASSERT_EQ(1, msListLen((struct MsList*)list));
  if (msListLen((struct MsList*)list) == 1) {
    MS_ASSERT_EQ(7, msIntWordValue(((struct MsList*)list)->items[0]));
  }
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, appendRejectsInvalidDepth) {
  for (int depth = 0; depth <= 2; depth += 2) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewList(fixture.L, 0)));
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 7)));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_APPEND, (uint8_t)depth, 0));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    const char* errorMessage = msStateErrorMessage(fixture.L);
    MS_ASSERT_TRUE(errorMessage != NULL);
    if (errorMessage != NULL) {
      MS_ASSERT_TRUE(strstr(errorMessage, "invalid append depth") != NULL);
    }
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, dictAddUsesDepthAndReplacesInOrder) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* dict = msNewDict(fixture.L);
  struct MsObject* sentinel = msVmFixtureTestInt(&fixture, 99);
  struct MsObject* firstKey = (struct MsObject*)msStringFromCStr(&fixture.L->heap, "first");
  struct MsObject* secondKey = (struct MsObject*)msStringFromCStr(&fixture.L->heap, "second");
  struct MsObject* values[] = {
    msVmFixtureTestInt(&fixture, 1), msVmFixtureTestInt(&fixture, 2), msVmFixtureTestInt(&fixture, 3)
  };
  struct MsObject* constants[] = {dict, sentinel, firstKey, secondKey, values[0], values[1], values[2]};
  for (int i = 0; i < (int)MS_ARRAY_LEN(constants); ++i) {
    MS_ASSERT_EQ(i, msProtoAddConst(&fixture.builder, constants[i]));
  }
  int pc = 0;
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 4));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, 2, 0));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 3));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 5));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, 2, 0));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 6));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, 2, 0));
  MS_ASSERT_EQ(pc++, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result == sentinel);
  MS_ASSERT_EQ(2, msDictLen((struct MsDict*)dict));
  MS_ASSERT_TRUE(msDictGetValue(fixture.L, (struct MsDict*)dict, firstKey) == values[2]);
  MS_ASSERT_TRUE(msDictGetValue(fixture.L, (struct MsDict*)dict, secondKey) == values[1]);
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  MS_ASSERT_TRUE(msDictNext((struct MsDict*)dict, &cursor, &key, &value));
  MS_ASSERT_TRUE(key == firstKey && value == values[2]);
  MS_ASSERT_TRUE(msDictNext((struct MsDict*)dict, &cursor, &key, &value));
  MS_ASSERT_TRUE(key == secondKey && value == values[1]);
  MS_ASSERT_TRUE(!msDictNext((struct MsDict*)dict, &cursor, &key, &value));
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, dictAddRejectsInvalidDepthAndTarget) {
  for (int depth = 0; depth <= 2; depth += 2) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewDict(fixture.L)));
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
    MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 2)));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, (uint8_t)depth, 0));
    MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid dict add depth") != NULL);
    msVmFixtureDestroy(&fixture);
  }

  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 0)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 2)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, 1, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "dict add requires a dict target") != NULL);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, dictAddPropagatesUnhashableKey) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msNewDict(fixture.L)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msNewList(fixture.L, 0)));
  MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 2)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_DICT_ADD, 1, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "unhashable") != NULL);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, setOpcodesReportTask32Placeholder) {
  const MsOpCode ops[] = {MS_OP_BUILD_SET, MS_OP_SET_ADD};
  for (size_t i = 0; i < MS_ARRAY_LEN(ops); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, ops[i], 1, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L),
        "set type not implemented (task 32)") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, tailCallReusesCurrentFrame) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  enum { levelCount = 12 };
  struct MsProtoBuilder builders[levelCount];
  struct MsProto* protos[levelCount];
  for (int i = 0; i < levelCount; ++i) {
    msVmTestCallProtoBuilderInit(fixture.L, &builders[i], 2);
    builders[i].proto.localCount = i % 3;
    protos[i] = NULL;
  }

  struct MsObject* nextFunction = NULL;
  for (int i = levelCount - 1; i >= 0; --i) {
    if (i == levelCount - 1) {
      MS_ASSERT_EQ(0, msProtoAddConst(&builders[i], msVmFixtureTestInt(&fixture, 42)));
      MS_ASSERT_EQ(0, msProtoEmitABC(&builders[i], MS_OP_LOAD_CONST, 0, 0));
    } else {
      MS_ASSERT_EQ(0, msProtoAddConst(&builders[i], nextFunction));
      MS_ASSERT_EQ(0, msProtoEmitABC(&builders[i], MS_OP_LOAD_CONST, 0, 0));
      MS_ASSERT_EQ(1, msProtoEmitABC(&builders[i], MS_OP_TAIL_CALL, 0, 0));
    }
    int returnPc = i == levelCount - 1 ? 1 : 2;
    MS_ASSERT_EQ(returnPc, msProtoEmitABC(&builders[i], MS_OP_RETURN, 0, 0));
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&builders[i], &protos[i]));
    nextFunction = msNewFunction(fixture.L, protos[i]);
    MS_ASSERT_TRUE(nextFunction != NULL);
  }

  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, nextFunction));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(MS_VM_FRAMES_INIT_CAP, fixture.co.framesCap);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  for (int i = 0; i < levelCount; ++i) {
    msProtoFree(protos[i]);
  }
  msVmFixtureDestroy(&fixture);
}

static void msVmFixtureInitTailBindingCall(struct MsVmFixture* fixture, bool withPositionals) {
  msVmFixtureInit(fixture);
  struct MsProtoBuilder targetBuilder;
  msVmTestCallProtoBuilderInit(fixture->L, &targetBuilder, 4);
  targetBuilder.proto.name = msStringFromCStr(&fixture->L->heap, "target");
  targetBuilder.proto.paramCount = 1;
  targetBuilder.proto.localCount = 65;
  targetBuilder.proto.defaultCount = 1;
  targetBuilder.proto.hasVarArgs = true;
  targetBuilder.proto.hasKwArgs = true;
  targetBuilder.proto.paramNames = msAlloc(sizeof(*targetBuilder.proto.paramNames));
  MS_ASSERT_TRUE(targetBuilder.proto.paramNames != NULL);
  targetBuilder.proto.paramNames[0] = msStringFromCStr(&fixture->L->heap, "first");
  for (int i = 0; i < 3; ++i) {
    MS_ASSERT_EQ(i, msProtoEmitABC(&targetBuilder, MS_OP_LOAD_LOCAL, (uint8_t)i, 0));
  }
  MS_ASSERT_EQ(3, msProtoEmitABC(&targetBuilder, MS_OP_BUILD_LIST, 3, 0));
  MS_ASSERT_EQ(4, msProtoEmitABC(&targetBuilder, MS_OP_RETURN, 0, 0));
  struct MsProto* targetProto = NULL;
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&targetBuilder, &targetProto));
  struct MsObject* target = msNewFunction(fixture->L, targetProto);
  struct MsObject** defaults = msAlloc(sizeof(*defaults));
  MS_ASSERT_TRUE(defaults != NULL);
  defaults[0] = msVmFixtureTestInt(fixture, 10);
  msFunctionAttachDefaults((struct MsFunction*)target, defaults, 1);

  MS_ASSERT_EQ(0, msProtoAddConst(&fixture->builder, target));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, 0));
  int valueCount = withPositionals ? 3 : 1;
  const int64_t values[] = {1, 2, 3};
  for (int i = 0; i < valueCount; ++i) {
    struct MsObject* value = msVmFixtureTestInt(fixture, withPositionals ? values[i] : 40);
    MS_ASSERT_EQ(i + 1, msProtoAddConst(&fixture->builder, value));
    MS_ASSERT_EQ(i + 1, msProtoEmitABC(&fixture->builder, MS_OP_LOAD_CONST, 0, (uint16_t)(i + 1)));
  }
  struct MsObject* namesObject = msNewList(fixture->L, 1);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture->L, (struct MsList*)namesObject,
      (struct MsObject*)msStringFromCStr(&fixture->L->heap, "other")));
  int namesIndex = valueCount + 1;
  MS_ASSERT_EQ(namesIndex, msProtoAddConst(&fixture->builder, namesObject));
  MS_ASSERT_EQ(valueCount + 1,
      msProtoEmitABC(&fixture->builder, MS_OP_TAIL_CALL, withPositionals ? 2 : 0, (uint16_t)(namesIndex + 1)));
  MS_ASSERT_EQ(valueCount + 2, msProtoEmitABC(&fixture->builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(namesIndex + 1, msProtoAddProto(&fixture->builder, targetProto));
}

static void msVmTestAssertTailBindingResult(struct MsVmFixture* fixture, bool withPositionals) {
  MS_ASSERT_EQ(MS_OK, fixture->status);
  MS_ASSERT_TRUE(fixture->result != NULL);
  if (fixture->result == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(fixture->result));
  struct MsList* result = (struct MsList*)fixture->result;
  MS_ASSERT_EQ(3, msListLen(result));
  if (msListLen(result) != 3) {
    return;
  }
  MS_ASSERT_EQ(withPositionals ? 1 : 10, msIntWordValue(result->items[0]));
  struct MsList* rest = (struct MsList*)result->items[1];
  MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(result->items[1]));
  MS_ASSERT_EQ(withPositionals ? 1 : 0, msListLen(rest));
  if (withPositionals && msListLen(rest) == 1) {
    MS_ASSERT_EQ(2, msIntWordValue(rest->items[0]));
  }
  MS_ASSERT_EQ(MS_TYPE_DICT, msObjectTag(result->items[2]));
  struct MsDict* options = (struct MsDict*)result->items[2];
  MS_ASSERT_EQ(1, msDictLen(options));
  if (msDictLen(options) == 1) {
    MS_ASSERT_EQ(withPositionals ? 3 : 40, msIntWordValue(options->entries[0].value));
  }
}

MS_TEST(vm, tailCallBindsDefaultsVarArgsAndKwArgs) {
  struct MsVmFixture fixture;
  msVmFixtureInitTailBindingCall(&fixture, false);
  msVmFixtureRun(&fixture);
  msVmTestAssertTailBindingResult(&fixture, false);
  MS_ASSERT_EQ(128, fixture.co.stackCap);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInitTailBindingCall(&fixture, true);
  msVmFixtureRun(&fixture);
  msVmTestAssertTailBindingResult(&fixture, true);
  MS_ASSERT_EQ(128, fixture.co.stackCap);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, tailCallAllocationFailuresRestore) {
  bool sawSuccess = false;
  bool sawPostBindingStackOom = false;
  for (int64_t failAfter = 0; failAfter < 32 && !sawSuccess; ++failAfter) {
    struct MsVmFixture fixture;
    msVmFixtureInitTailBindingCall(&fixture, true);
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));
    msMemSetFailAfter(failAfter);
    fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
    msMemSetFailAfter(-1);
    MS_ASSERT_TRUE(fixture.status == MS_OK || fixture.status == MS_ERROR_OOM);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    if (fixture.status == MS_OK) {
      sawSuccess = true;
      MS_ASSERT_EQ(1, fixture.co.stackTop);
      msVmTestAssertTailBindingResult(&fixture, true);
    } else {
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
      MS_ASSERT_TRUE(fixture.result == NULL);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
    }
    if (failAfter == 9) {
      sawPostBindingStackOom = true;
      MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
      MS_ASSERT_EQ(64, fixture.co.stackCap);
      MS_ASSERT_TRUE(fixture.co.scratch != NULL);
      if (fixture.co.scratch != NULL) {
        MS_ASSERT_EQ(1, msIntWordValue(fixture.co.scratch[0]));
        MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(fixture.co.scratch[1]));
        MS_ASSERT_EQ(MS_TYPE_DICT, msObjectTag(fixture.co.scratch[2]));
        struct MsList* rest = (struct MsList*)fixture.co.scratch[1];
        MS_ASSERT_EQ(1, msListLen(rest));
        if (msListLen(rest) == 1) {
          MS_ASSERT_EQ(2, msIntWordValue(rest->items[0]));
        }
        struct MsDict* options = (struct MsDict*)fixture.co.scratch[2];
        MS_ASSERT_EQ(1, msDictLen(options));
        if (msDictLen(options) == 1) {
          MS_ASSERT_EQ(3, msIntWordValue(options->entries[0].value));
        }
      }
    }
    msVmFixtureDestroy(&fixture);
  }
  MS_ASSERT_TRUE(sawSuccess);
  MS_ASSERT_TRUE(sawPostBindingStackOom);
}

MS_TEST(vm, recursiveCallOverflowRestoresCoroutine) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.localCount = 0;
  fixture.builder.proto.stackSize = 2;
  struct MsString* name = msStringFromCStr(&fixture.L->heap, "recur");
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, (struct MsObject*)name));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 0));
  msProtoSetLine(&fixture.builder, 37);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));
  struct MsObject* function = msNewFunction(fixture.L, fixture.proto);
  MS_ASSERT_TRUE(function != NULL);
  MS_ASSERT_EQ(MS_OK, msStateSetGlobal(fixture.L, name, function));

  fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(fixture.L));
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(msExceptionIsA(fixture.L, fixture.L->error,
      msExceptionTypeOf(fixture.L, MS_EXC_RECURSION_ERROR)));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L),
      "RecursionError: maximum recursion depth exceeded") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, coroutineCanRunNewProtoAfterError) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  msVmFixtureRunBinary(&fixture, MS_OP_DIV,
      msVmFixtureTestInt(&fixture, 1), msVmFixtureTestInt(&fixture, 0));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(fixture.L), "test.ms:17: division by zero"));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);

  msStateClearError(fixture.L);
  msProtoFree(fixture.proto);
  fixture.proto = NULL;
  msProtoBuilderDestroy(&fixture.builder);
  msVmTestCallProtoBuilderInit(fixture.L, &fixture.builder, 1);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 42)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(42, msIntWordValue(fixture.result));
  }
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmTestCLocatedError(MsState* L, int64_t argc, struct MsObject** argv) {
  (void)argc;
  (void)argv;
  msRaiseRuntimeError(L, "test.ms:23: TypeError: located callback failure");
  return NULL;
}

MS_TEST(vm, cFunctionCallPreservesExistingLocation) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* function = msNewCFunction(fixture.L,
      msStringFromCStr(&fixture.L->heap, "locatedError"), msVmTestCLocatedError);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, function));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 19);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  const char* message = msStateErrorMessage(fixture.L);
  const char* expected = "test.ms:23: TypeError: located callback failure";
  if (strcmp(message, expected) != 0) {
    printf("actual error: %s\n", message);
  }
  MS_ASSERT_EQ(0, strcmp(message, expected));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmTestCForeignLocatedError(MsState* L, int64_t argc, struct MsObject** argv) {
  (void)argc;
  (void)argv;
  msRaiseRuntimeError(L, "other.ms:7: TypeError: foreign callback failure");
  return NULL;
}

MS_TEST(vm, cFunctionCallPreservesForeignLocation) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* function = msNewCFunction(fixture.L,
      msStringFromCStr(&fixture.L->heap, "foreignLocatedError"), msVmTestCForeignLocatedError);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, function));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  msProtoSetLine(&fixture.builder, 19);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  const char* message = msStateErrorMessage(fixture.L);
  const char* expected = "other.ms:7: TypeError: foreign callback failure";
  if (strcmp(message, expected) != 0) {
    printf("actual error: %s\n", message);
  }
  MS_ASSERT_EQ(0, strcmp(message, expected));
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, allocationFailuresRestoreAndDoNotLeak) {
  bool sawResultAllocationOom = false;
  bool sawSuccess = false;
  for (int64_t failAfter = 0; failAfter <= 39; ++failAfter) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 4095)));
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_ADD, 0, 0));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));

    msMemSetFailAfter(failAfter);
    fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
    msMemSetFailAfter(-1);
    MS_ASSERT_TRUE(fixture.status == MS_OK || fixture.status == MS_ERROR_OOM);
    if (failAfter == 2) {
      MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
      sawResultAllocationOom = fixture.status == MS_ERROR_OOM;
    }
    if (fixture.status == MS_OK) {
      sawSuccess = true;
      MS_ASSERT_TRUE(fixture.result != NULL);
      if (fixture.result != NULL) {
        MS_ASSERT_EQ(4096, msIntWordValue(fixture.result));
      }
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(1, fixture.co.stackTop);
    } else {
      MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
      MS_ASSERT_TRUE(fixture.result == NULL);
      MS_ASSERT_EQ(0, fixture.co.frameCount);
      MS_ASSERT_EQ(0, fixture.co.stackTop);
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
    }
    msVmFixtureDestroy(&fixture);
  }
  MS_ASSERT_TRUE(sawResultAllocationOom);
  MS_ASSERT_TRUE(sawSuccess);
}

MS_TEST(vm, targetedAllocationFailuresSetOom) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsProto* proto = msVmTestRawProto();
  struct MsString* globalName = msStringFromCStr(&L->heap, "oomGlobal");
  struct MsString* functionName = msStringFromCStr(&L->heap, "oomFunction");
  struct MsObject* value = msNewInt(L, INT64_MAX);
  struct MsObject* lhs = (struct MsObject*)msStringFromCStr(&L->heap, "left");
  struct MsObject* rhs = (struct MsObject*)msStringFromCStr(&L->heap, "right");
  MS_ASSERT_TRUE(proto != NULL);
  MS_ASSERT_TRUE(globalName != NULL);
  MS_ASSERT_TRUE(functionName != NULL);
  MS_ASSERT_TRUE(value != NULL);
  MS_ASSERT_TRUE(lhs != NULL);
  MS_ASSERT_TRUE(rhs != NULL);

  int filler = 0;
  while (L->globalsLen < L->globalsCap) {
    char fillerName[32];
    snprintf(fillerName, sizeof(fillerName), "filler_%d", filler++);
    struct MsString* name = msStringFromCStr(&L->heap, fillerName);
    MS_ASSERT_TRUE(name != NULL);
    MS_ASSERT_EQ(MS_OK, msStateSetGlobal(L, name, value));
  }
  msMemSetFailAfter(0);
  MsResult status = msStateSetGlobal(L, globalName, value);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, status);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
  MS_ASSERT_EQ(L->globalsCap, L->globalsLen);
  MS_ASSERT_TRUE(L->globalsCap > 0);
  msStateClearError(L);

  msMemSetFailAfter(0);
  struct MsObject* function = msNewFunction(L, proto);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(function == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
  msStateClearError(L);

  msMemSetFailAfter(0);
  function = msNewCFunction(L, functionName, msVmTestCAddOne);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(function == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
  msStateClearError(L);

  for (int64_t failAfter = 0; failAfter <= 1; ++failAfter) {
    msMemSetFailAfter(failAfter);
    struct MsObject* concatenated = msObjectBinaryOp(L, MS_OP_ADD, lhs, rhs);
    msMemSetFailAfter(-1);
    MS_ASSERT_TRUE(concatenated == NULL);
    MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
    MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
    msStateClearError(L);
  }

  msMemSetFailAfter(0);
  struct MsObject* arithmetic = msObjectBinaryOp(L, MS_OP_BITAND, value, value);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(arithmetic == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
  msStateClearError(L);

  char longMessage[129];
  memset(longMessage, 'e', 128);
  longMessage[128] = '\0';
  for (int64_t failAfter = 0; failAfter <= 2; ++failAfter) {
    size_t rootDepth = L->gc.rootCount;
    msMemSetFailAfter(failAfter);
    msRaiseRuntimeError(L, "formatted %s", longMessage);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
    MS_ASSERT_TRUE(L->error == NULL);
    MS_ASSERT_TRUE(msStateErrorMessage(L) == NULL);
    MS_ASSERT_EQ(rootDepth, L->gc.rootCount);
    msStateClearError(L);
  }

  msProtoFree(proto);
  msVmTestCloseState(L);
}

MS_TEST(vm, stateCreationOomEventuallySucceeds) {
  bool sawSuccess = false;
  for (int64_t failAfter = 0; failAfter <= 512; ++failAfter) {
    msMemResetStats();
    msMemSetFailAfter(failAfter);
    MsState* L = msNewState();
    msMemSetFailAfter(-1);
    if (L == NULL) {
      struct MsMemStats stats;
      msMemGetStats(&stats);
      MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
    } else {
      sawSuccess = true;
      msVmTestCloseState(L);
    }
  }
  MS_ASSERT_TRUE(sawSuccess);
}

MS_TEST(vm, locationFormattingOomReturnsOom) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "missing")));
  msProtoSetLine(&fixture.builder, 41);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  MS_ASSERT_EQ(MS_OK, msProtoBuild(&fixture.builder, &fixture.proto));

  msMemSetFailAfter(2);
  fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
  MS_ASSERT_TRUE(msStateErrorMessage(fixture.L) == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, deepEvaluationStackGrowsInSingleProto) {
  enum { valueCount = 65 };
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  fixture.builder.proto.stackSize = valueCount;
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  for (int i = 0; i < valueCount; ++i) {
    MS_ASSERT_EQ(i, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  }
  for (int i = 0; i < valueCount - 1; ++i) {
    MS_ASSERT_EQ(valueCount + i, msProtoEmitABC(&fixture.builder, MS_OP_ADD, 0, 0));
  }
  MS_ASSERT_EQ(2 * valueCount - 1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_TRUE(fixture.result != NULL);
  if (fixture.result != NULL) {
    MS_ASSERT_EQ(valueCount, msIntWordValue(fixture.result));
  }
  MS_ASSERT_TRUE(fixture.co.stackCap > 64);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(1, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, diagnosticUsesMatchingLineSegment) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "missing")));
  msProtoSetLine(&fixture.builder, 3);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_NOP, 0, 0));
  msProtoSetLine(&fixture.builder, 11);
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_NOP, 0, 0));
  msProtoSetLine(&fixture.builder, 29);
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_GLOBAL, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);

  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_EQ(3, fixture.proto->linesLen);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "test.ms:29: undefined name 'missing'") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, booleanIdentityUsesSingletons) {
  const bool values[][2] = {{true, true}, {false, false}, {true, false}};
  const bool expected[] = {true, true, false};
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    msVmFixtureRunBinary(&fixture, MS_OP_IS,
        msNewBool(fixture.L, values[i][0]), msNewBool(fixture.L, values[i][1]));
    msVmFixtureAssertBool(&fixture, expected[i]);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, instructionPointerOutsideCodeRestores) {
  const int32_t offsets[] = {1, -2};
  for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoEmitSAx(&fixture.builder, MS_OP_JUMP, offsets[i]));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "instruction pointer out of bounds") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msVmFixtureDestroy(&fixture);
  }
}

MS_TEST(vm, iterationOpcodesPopAndRangeIndex) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* list = msNewList(fixture.L, 1);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(fixture.L, (struct MsList*)list, msVmFixtureTestInt(&fixture, 7)));
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, list));
  fixture.builder.proto.localCount = 1;
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_GET_ITER, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitSAx(&fixture.builder, MS_OP_ITER_NEXT, 1));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_STORE_LOCAL, 0, 0));
  MS_ASSERT_EQ(4, msProtoEmitSAx(&fixture.builder, MS_OP_ITER_NEXT, 1));
  MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
  MS_ASSERT_EQ(6, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_LOCAL, 0, 0));
  MS_ASSERT_EQ(7, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(7, msIntWordValue(fixture.result));
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 11)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 22)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_POP, 1, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(11, msIntWordValue(fixture.result));
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, msRangeNew(fixture.L, 2, 5, 1)));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 1)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_INDEX, 0, 0));
  MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  MS_ASSERT_EQ(3, msIntWordValue(fixture.result));
  msVmFixtureDestroy(&fixture);
}

#ifdef NDEBUG
MS_TEST(vm, unsupportedOpcodeRestores) {
  const MsOpCode ops[] = {MS_OP_BUILD_TUPLE};
  for (size_t i = 0; i < sizeof(ops) / sizeof(ops[0]); ++i) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, ops[i], 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);

    MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "opcode not implemented") != NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);

    msStateClearError(fixture.L);
    struct MsProto* recovery = msVmTestRawProto();
    MS_ASSERT_TRUE(recovery != NULL);
    fixture.status = msCallProto(fixture.L, &fixture.co, recovery, 0, NULL, &fixture.result);
    MS_ASSERT_EQ(MS_OK, fixture.status);
    MS_ASSERT_TRUE(fixture.result == msNewNil(fixture.L));
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(1, fixture.co.stackTop);
    msProtoFree(recovery);
    msVmFixtureDestroy(&fixture);
  }
}
#endif

MS_TEST(vm, classOpcodesRejectMalformedStacks) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "Broken")));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 0)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_MAKE_CLASS, 1, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid class stack") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);

  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_CALL_METHOD, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid method call stack") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, classAllocationFailuresRestore) {
  for (int64_t failAfter = 0; failAfter <= 1; ++failAfter) {
    struct MsVmFixture fixture;
    msVmFixtureInit(&fixture);
    MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "Methodful")));
    MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, 0)));
    MS_ASSERT_EQ(2, msProtoAddConst(&fixture.builder,
        (struct MsObject*)msStringFromCStr(&fixture.L->heap, "method")));
    struct MsProto* methodProto = msVmTestRawProto();
    struct MsObject* method = msNewFunction(fixture.L, methodProto);
    MS_ASSERT_EQ(3, msProtoAddConst(&fixture.builder, method));
    MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_NIL, 0, 0));
    MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 2));
    MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 3));
    MS_ASSERT_EQ(3, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
    MS_ASSERT_EQ(4, msProtoEmitABC(&fixture.builder, MS_OP_MAKE_CLASS, 1, 0));
    MS_ASSERT_EQ(5, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
    msVmFixtureRun(&fixture);
    MS_ASSERT_EQ(MS_OK, fixture.status);
    fixture.co.stackTop = 0;
    fixture.result = NULL;

    msMemSetFailAfter(failAfter);
    fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
    MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
    MS_ASSERT_TRUE(fixture.result == NULL);
    MS_ASSERT_EQ(0, fixture.co.frameCount);
    MS_ASSERT_EQ(0, fixture.co.stackTop);
    msProtoFree(methodProto);
    msVmFixtureDestroy(&fixture);
  }

  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* klass = msNewClass(fixture.L, msStringFromCStr(&fixture.L->heap, "Empty"));
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, klass));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_OK, fixture.status);
  fixture.co.stackTop = 0;
  fixture.result = NULL;
  msMemSetFailAfter(0);
  fixture.status = msCallProto(fixture.L, &fixture.co, fixture.proto, 0, NULL, &fixture.result);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, fixture.status);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(fixture.L));
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static struct MsObject* msVmTestCInitFailure(MsState* L, int64_t argc, struct MsObject** argv) {
  MS_UNUSED(argc);
  MS_UNUSED(argv);
  msRaiseRuntimeError(L, "initializer failed");
  return NULL;
}

MS_TEST(vm, classCInitializerErrorPropagates) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  struct MsObject* klass = msNewClass(fixture.L, msStringFromCStr(&fixture.L->heap, "Failing"));
  struct MsObject* init = msNewCFunction(fixture.L, fixture.L->initName, msVmTestCInitFailure);
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(fixture.L, (struct MsClass*)klass, fixture.L->initName, init));
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder, klass));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 0));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_CALL, 0, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "initializer failed") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

MS_TEST(vm, makeClassRejectsExtremeStaticCount) {
  struct MsVmFixture fixture;
  msVmFixtureInit(&fixture);
  MS_ASSERT_EQ(0, msProtoAddConst(&fixture.builder,
      (struct MsObject*)msStringFromCStr(&fixture.L->heap, "Broken")));
  MS_ASSERT_EQ(1, msProtoAddConst(&fixture.builder, msVmFixtureTestInt(&fixture, INT64_MAX)));
  MS_ASSERT_EQ(0, msProtoEmitABC(&fixture.builder, MS_OP_LOAD_CONST, 0, 1));
  MS_ASSERT_EQ(1, msProtoEmitABC(&fixture.builder, MS_OP_MAKE_CLASS, 1, 0));
  MS_ASSERT_EQ(2, msProtoEmitABC(&fixture.builder, MS_OP_RETURN, 0, 0));
  msVmFixtureRun(&fixture);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, fixture.status);
  MS_ASSERT_TRUE(fixture.result == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(fixture.L), "invalid class stack") != NULL);
  MS_ASSERT_EQ(0, fixture.co.frameCount);
  MS_ASSERT_EQ(0, fixture.co.stackTop);
  msVmFixtureDestroy(&fixture);
}

static const MsTestCase msTestCases[] = {
  {"Vm.StateLifecycleGlobalsAndErrors", testvmstateLifecycleGlobalsAndErrors},
  {"Vm.StateSizeAdditionChecksOverflow", testvmstateSizeAdditionChecksOverflow},
  {"Vm.ClassOpcodesRejectMalformedStacks", testvmclassOpcodesRejectMalformedStacks},
  {"Vm.ClassAllocationFailuresRestore", testvmclassAllocationFailuresRestore},
  {"Vm.ClassCInitializerErrorPropagates", testvmclassCInitializerErrorPropagates},
  {"Vm.MakeClassRejectsExtremeStaticCount", testvmmakeClassRejectsExtremeStaticCount},
  {"Vm.FunctionObjects", testvmfunctionObjects},
  {"Vm.FunctionBindArgsUsesDefaultsAndReportsPositionals", testvmfunctionBindArgsUsesDefaultsAndReportsPositionals},
  {"Vm.FunctionBindArgsBindsKeywordsAndReportsErrors", testvmfunctionBindArgsBindsKeywordsAndReportsErrors},
  {"Vm.FunctionBindArgsPacksKeywordDicts", testvmfunctionBindArgsPacksKeywordDicts},
  {"Vm.FunctionBindArgsCombinesDefaultsVarArgsAndKwArgs", testvmfunctionBindArgsCombinesDefaultsVarArgsAndKwArgs},
  {"Vm.FunctionBindArgsKwArgAllocationFailuresPropagate", testvmfunctionBindArgsKwArgAllocationFailuresPropagate},
  {"Vm.FunctionBindArgsPacksFreshVarArgLists", testvmfunctionBindArgsPacksFreshVarArgLists},
  {"Vm.FunctionBindArgsVarArgAllocationFailuresPropagate", testvmfunctionBindArgsVarArgAllocationFailuresPropagate},
  {"Vm.SlowOperatorSemantics", testvmslowOperatorSemantics},
  {"Vm.CoroutineLifecycleAndNilReturn", testvmcoroutineLifecycleAndNilReturn},
  {"Vm.RaiseStoresExceptionAndRestoresEntry", testvmraiseStoresExceptionAndRestoresEntry},
  {"Vm.ExcInfoPushesTypeValueAndTraceback", testvmexcInfoPushesTypeValueAndTraceback},
  {"Vm.ExcInfoRejectsInvalidSlots", testvmexcInfoRejectsInvalidSlots},
  {"Vm.BooleanConstantsLoad", testvmbooleanConstantsLoad},
  {"Vm.PushFrameBuildsWindowAndGrows", testvmpushFrameBuildsWindowAndGrows},
  {"Vm.PushFrameValidatesArgumentsAndLimits", testvmpushFrameValidatesArgumentsAndLimits},
  {"Vm.PushFrameRelocatesAliasedArguments", testvmpushFrameRelocatesAliasedArguments},
  {"Vm.PushFrameGrowsScratchWithAliasedArguments", testvmpushFrameGrowsScratchWithAliasedArguments},
  {"Vm.PushFrameOomMatchesErrorState", testvmpushFrameOomMatchesErrorState},
  {"Vm.RunValidatesStopDepthAndRecoversAfterUnderflow", testvmrunValidatesStopDepthAndRecoversAfterUnderflow},
  {"Vm.ConstantsLocalsGlobalsAndMove", testvmconstantsLocalsGlobalsAndMove},
  {"Vm.JumpBackEdgeComputesLoop", testvmjumpBackEdgeComputesLoop},
  {"Vm.ConditionalJumpsCoverTruthiness", testvmconditionalJumpsCoverTruthiness},
  {"Vm.UndefinedGlobalReportsLocationAndRestores", testvmundefinedGlobalReportsLocationAndRestores},
  {"Vm.InvalidOperandsReportRuntimeErrors", testvminvalidOperandsReportRuntimeErrors},
  {"Vm.IntegerArithmeticAndShiftBoundaries", testvmintegerArithmeticAndShiftBoundaries},
  {"Vm.NumericArithmeticPromotesToFloat", testvmnumericArithmeticPromotesToFloat},
  {"Vm.ArithmeticErrorsRestoreCoroutine", testvmarithmeticErrorsRestoreCoroutine},
  {"Vm.UnaryArithmeticAndTruthiness", testvmunaryArithmeticAndTruthiness},
  {"Vm.NumericComparisonsAreExact", testvmnumericComparisonsAreExact},
  {"Vm.NanZeroAndBoundaryComparisons", testvmnanZeroAndBoundaryComparisons},
  {"Vm.StringComparisonsAndIdentity", testvmstringComparisonsAndIdentity},
  {"Vm.ComparisonChainsJumpToSharedReturn", testvmcomparisonChainsJumpToSharedReturn},
  {"Vm.ComparisonChainShortCircuitsErrorTail", testvmcomparisonChainShortCircuitsErrorTail},
  {"Vm.InvalidComparisonChainOpcodeRestoresCoroutine", testvminvalidComparisonChainOpcodeRestoresCoroutine},
  {"Vm.MakeFunctionWithDefaultsOwnsValues", testvmmakeFunctionWithDefaultsOwnsValues},
  {"Vm.MakeFunctionAllocationOomRestores", testvmmakeFunctionAllocationOomRestores},
  {"Vm.MakeFunctionRejectsInvalidDefaultCounts", testvmmakeFunctionRejectsInvalidDefaultCounts},
  {"Vm.MakeFunctionValidatesEvaluationStack", testvmmakeFunctionValidatesEvaluationStack},
  {"Vm.ScriptFunctionCallReturns42", testvmscriptFunctionCallReturns42},
  {"Vm.NestedScriptCallsGrowFrameArray", testvmnestedScriptCallsGrowFrameArray},
  {"Vm.CFunctionCallReturnsAndPropagatesErrors", testvmcFunctionCallReturnsAndPropagatesErrors},
  {"Vm.PublicCallRootsArgumentsAndRestoresDepth", testvmpublicCallRootsArgumentsAndRestoresDepth},
  {"Vm.PublicMethodRestoresRootDepth", testvmpublicMethodRestoresRootDepth},
  {"Vm.PublicMethodRootsArgumentsDuringLookup", testvmpublicMethodRootsArgumentsDuringLookup},
  {"Vm.PublicCallErrorsRestoreDepthAndRecover", testvmpublicCallErrorsRestoreDepthAndRecover},
  {"Vm.PublicHasAttrRootsReceiverDuringNameAllocation", testvmpublicHasAttrRootsReceiverDuringNameAllocation},
  {"Vm.PublicSetAttrRootsReceiverAndValue", testvmpublicSetAttrRootsReceiverAndValue},
  {"Vm.PublicDelAttrRootsReceiverDuringNameAllocation", testvmpublicDelAttrRootsReceiverDuringNameAllocation},
  {"Vm.PublicGetAttrRootsGraphDuringBoundMethodCreation", testvmpublicGetAttrRootsGraphDuringBoundMethodCreation},
  {"Vm.KeywordCallBindsScriptFunction", testvmkeywordCallBindsScriptFunction},
  {"Vm.CKeywordCallArgvAndCountRestore", testvmcKeywordCallArgvAndCountRestore},
  {"Vm.CTailCallReturnsAndRestoresKeywordCount", testvmcTailCallReturnsAndRestoresKeywordCount},
  {"Vm.CKeywordCallArgvOomRestores", testvmcKeywordCallArgvOomRestores},
  {"Vm.NestedCCallsRestoreKeywordCount", testvmnestedCCallsRestoreKeywordCount},
  {"Vm.CCallsKeepArgvStableAcrossSameCoroutineReentry", testvmcCallsKeepArgvStableAcrossSameCoroutineReentry},
  {"Vm.KeywordCallDictStorageOomRestores", testvmkeywordCallDictStorageOomRestores},
  {"Vm.KeywordAndTailCallsRejectMalformedTablesAndUnderflow",
    testvmkeywordAndTailCallsRejectMalformedTablesAndUnderflow},
  {"Vm.CallValidationReportsLocationAndRestores", testvmcallValidationReportsLocationAndRestores},
  {"Vm.CallRejectsUnsupportedFunctionKinds", testvmcallRejectsUnsupportedFunctionKinds},
  {"Vm.MultiReturnBuildsList", testvmmultiReturnBuildsList},
  {"Vm.FormatValueDefaultsAndAppliesSpec", testvmformatValueDefaultsAndAppliesSpec},
  {"Vm.FormatValueRejectsInvalidSpecAndType", testvmformatValueRejectsInvalidSpecAndType},
  {"Vm.BuildStringConcatenatesInOrderAndSupportsEmpty", testvmbuildStringConcatenatesInOrderAndSupportsEmpty},
  {"Vm.BuildStringRejectsMissingResultSlot", testvmbuildStringRejectsMissingResultSlot},
  {"Vm.FormatAndBuildStringRecoverAfterUnderflow", testvmformatAndBuildStringRecoverAfterUnderflow},
  {"Vm.BuildStringAllocationFailureRestores", testvmbuildStringAllocationFailureRestores},
  {"Vm.IndexOperationsRejectInvalidOperandsAndRestore", testvmindexOperationsRejectInvalidOperandsAndRestore},
  {"Vm.SliceMutationErrorsPreserveOom", testvmsliceMutationErrorsPreserveOom},
  {"Vm.SliceReadsListAndString", testvmsliceReadsListAndString},
  {"Vm.SliceOpcodesRejectUnderflow", testvmsliceOpcodesRejectUnderflow},
  {"Vm.BuildContainersRecoverAfterUnderflow", testvmbuildContainersRecoverAfterUnderflow},
  {"Vm.AppendExtendsList", testvmappendExtendsList},
  {"Vm.AppendUsesDepthTwoTarget", testvmappendUsesDepthTwoTarget},
  {"Vm.AppendRejectsInvalidDepth", testvmappendRejectsInvalidDepth},
  {"Vm.DictAddUsesDepthAndReplacesInOrder", testvmdictAddUsesDepthAndReplacesInOrder},
  {"Vm.DictAddRejectsInvalidDepthAndTarget", testvmdictAddRejectsInvalidDepthAndTarget},
  {"Vm.DictAddPropagatesUnhashableKey", testvmdictAddPropagatesUnhashableKey},
  {"Vm.SetOpcodesReportTask32Placeholder", testvmsetOpcodesReportTask32Placeholder},
  {"Vm.TailCallReusesCurrentFrame", testvmtailCallReusesCurrentFrame},
  {"Vm.TailCallBindsDefaultsVarArgsAndKwArgs", testvmtailCallBindsDefaultsVarArgsAndKwArgs},
  {"Vm.TailCallAllocationFailuresRestore", testvmtailCallAllocationFailuresRestore},
  {"Vm.RecursiveCallOverflowRestoresCoroutine", testvmrecursiveCallOverflowRestoresCoroutine},
  {"Vm.CoroutineCanRunNewProtoAfterError", testvmcoroutineCanRunNewProtoAfterError},
  {"Vm.CFunctionCallPreservesExistingLocation", testvmcFunctionCallPreservesExistingLocation},
  {"Vm.CFunctionCallPreservesForeignLocation", testvmcFunctionCallPreservesForeignLocation},
  {"Vm.AllocationFailuresRestoreAndDoNotLeak", testvmallocationFailuresRestoreAndDoNotLeak},
  {"Vm.TargetedAllocationFailuresSetOom", testvmtargetedAllocationFailuresSetOom},
  {"Vm.StateCreationOomEventuallySucceeds", testvmstateCreationOomEventuallySucceeds},
  {"Vm.LocationFormattingOomReturnsOom", testvmlocationFormattingOomReturnsOom},
  {"Vm.DeepEvaluationStackGrowsInSingleProto", testvmdeepEvaluationStackGrowsInSingleProto},
  {"Vm.DiagnosticUsesMatchingLineSegment", testvmdiagnosticUsesMatchingLineSegment},
  {"Vm.BooleanIdentityUsesSingletons", testvmbooleanIdentityUsesSingletons},
  {"Vm.InstructionPointerOutsideCodeRestores", testvminstructionPointerOutsideCodeRestores},
  {"Vm.IterationOpcodesPopAndRangeIndex", testvmiterationOpcodesPopAndRangeIndex},
#ifdef NDEBUG
  {"Vm.UnsupportedOpcodeRestores", testvmunsupportedOpcodeRestores},
#endif
};

MS_TEST_MAIN(msTestCases)
