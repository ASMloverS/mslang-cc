#include "vm/ms_function.h"

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

struct MsObject* msNewFunction(MsState* L, struct MsProto* proto) {
  if (proto == NULL) {
    return NULL;
  }
  struct MsFunction* function = (struct MsFunction*)msObjectAlloc(&L->heap, MS_TYPE_FUNCTION,
      sizeof(struct MsFunction));
  if (function == NULL) {
    L->error = NULL;
    L->errorResult = MS_ERROR_OOM;
    return NULL;
  }
  function->proto = proto;
  function->upvalues = NULL;
  function->upvalueCount = 0;
  function->defaults = NULL;
  function->defaultsLen = 0;
  return (struct MsObject*)function;
}

struct MsObject* msNewCFunction(MsState* L, struct MsString* name, MsCFunction func) {
  if (func == NULL) {
    return NULL;
  }
  struct MsCFunctionObject* function = (struct MsCFunctionObject*)msObjectAlloc(&L->heap,
      MS_TYPE_C_FUNCTION, sizeof(struct MsCFunctionObject));
  if (function == NULL) {
    L->error = NULL;
    L->errorResult = MS_ERROR_OOM;
    return NULL;
  }
  function->name = name;
  function->func = func;
  return (struct MsObject*)function;
}

struct MsProto* msFunctionProto(const struct MsObject* fn) {
  if (fn == NULL || msObjectTag(fn) != MS_TYPE_FUNCTION) {
    return NULL;
  }
  return ((const struct MsFunction*)fn)->proto;
}

MsCFunction msAsCFunction(const struct MsObject* fn) {
  if (fn == NULL || msObjectTag(fn) != MS_TYPE_C_FUNCTION) {
    return NULL;
  }
  return ((const struct MsCFunctionObject*)fn)->func;
}

void msFunctionAttachDefaults(struct MsFunction* fn, struct MsObject** defaults, int defaultsLen) {
  MS_ASSERT(fn != NULL);
  MS_ASSERT(fn->proto != NULL);
  MS_ASSERT(defaultsLen >= 0);
  MS_ASSERT(defaultsLen == fn->proto->defaultCount);
  MS_ASSERT(defaultsLen == 0 || defaults != NULL);
  MS_ASSERT(fn->defaults == NULL);
  MS_ASSERT(fn->defaultsLen == 0);
  fn->defaults = defaults;
  fn->defaultsLen = defaultsLen;
}

#define MS_FUNCTION_MAX_PARAMS 256

static MsResult msFunctionErrorResult(MsState* L) {
  return msStateErrorResult(L) == MS_ERROR_OOM ? MS_ERROR_OOM : MS_ERROR_RUNTIME;
}

static MsResult msFunctionRuntimeError(MsState* L, const char* message) {
  msRaiseRuntimeError(L, "RuntimeError: %s", message);
  return msFunctionErrorResult(L);
}

MsResult msFunctionBindArgs(MsState* L, struct MsFunction* fn,
    const struct MsCallArgs* args, struct MsObject** slots) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (fn == NULL || fn->proto == NULL || args == NULL || args->posLen < 0 || args->kwLen < 0
      || (args->posLen > 0 && args->pos == NULL)) {
    return msFunctionRuntimeError(L, "invalid function binding arguments");
  }
  struct MsProto* proto = fn->proto;
  if (proto->paramCount < 0 || proto->paramCount > MS_FUNCTION_MAX_PARAMS
      || proto->defaultCount < 0 || proto->defaultCount > proto->paramCount) {
    return msFunctionRuntimeError(L, "invalid function parameter metadata");
  }
  int boundCount = proto->paramCount + (proto->hasVarArgs ? 1 : 0) + (proto->hasKwArgs ? 1 : 0);
  if (proto->localCount < boundCount || (boundCount > 0 && slots == NULL)) {
    return msFunctionRuntimeError(L, "invalid function parameter metadata");
  }
  if (args->kwLen != 0) {
    return msFunctionRuntimeError(L, "keyword calls not supported");
  }
  if (proto->hasKwArgs) {
    msRaiseRuntimeError(L, "variadic calls not supported");
    return msFunctionErrorResult(L);
  }
  const char* functionName = proto->name != NULL ? msStringData(proto->name) : "<function>";
  if (!proto->hasVarArgs && args->posLen > proto->paramCount) {
    msRaiseTypeError(L, "%s() takes at most %d positional argument(s) (%d given)",
        functionName, proto->paramCount, args->posLen);
    return msFunctionErrorResult(L);
  }

  int positionalCount = args->posLen < proto->paramCount ? args->posLen : proto->paramCount;
  bool filled[MS_FUNCTION_MAX_PARAMS] = {false};
  for (int i = 0; i < positionalCount; ++i) {
    slots[i] = args->pos[i];
    filled[i] = true;
  }
  int requiredCount = proto->paramCount - proto->defaultCount;
  for (int i = positionalCount; i < requiredCount; ++i) {
    if (filled[i]) {
      continue;
    }
    if (proto->paramNames == NULL || proto->paramNames[i] == NULL) {
      return msFunctionRuntimeError(L, "invalid function parameter names");
    }
    msRaiseTypeError(L, "%s() missing required positional argument '%s'",
        functionName, msStringData(proto->paramNames[i]));
    return msFunctionErrorResult(L);
  }
  for (int i = requiredCount; i < proto->paramCount; ++i) {
    if (filled[i]) {
      continue;
    }
    int defaultIndex = i - requiredCount;
    if (fn->defaultsLen < 0 || defaultIndex >= fn->defaultsLen || fn->defaults == NULL
        || fn->defaults[defaultIndex] == NULL) {
      return msFunctionRuntimeError(L, "invalid function default metadata");
    }
    slots[i] = fn->defaults[defaultIndex];
    filled[i] = true;
  }
  if (proto->hasVarArgs) {
    int surplus = args->posLen - positionalCount;
    struct MsObject* packed = msNewList(L, surplus);
    if (packed == NULL) {
      return msFunctionErrorResult(L);
    }
    slots[proto->paramCount] = packed;
    struct MsList* list = (struct MsList*)packed;
    for (int i = positionalCount; i < args->posLen; ++i) {
      MsResult result = msListAppend(L, list, args->pos[i]);
      if (result != MS_OK) {
        return result;
      }
    }
  }
  return MS_OK;
}

bool msFunctionIsCallable(const struct MsObject* obj) {
  if (obj == NULL) {
    return false;
  }
  MsTypeTag tag = msObjectTag(obj);
  return tag == MS_TYPE_FUNCTION || tag == MS_TYPE_C_FUNCTION;
}

void msFunctionReleaseStorage(struct MsFunction* fn) {
  MS_ASSERT(fn != NULL);
  msFree(fn->defaults);
  fn->defaults = NULL;
  fn->defaultsLen = 0;
}
