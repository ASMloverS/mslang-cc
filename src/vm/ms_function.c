#include "vm/ms_function.h"

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_upvalue.h"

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

void msFunctionAttachUpvalues(struct MsFunction* fn, struct MsUpvalue** upvalues, int upvalueCount) {
  MS_ASSERT(fn != NULL);
  MS_ASSERT(fn->proto != NULL);
  MS_ASSERT(upvalueCount >= 0);
  MS_ASSERT(upvalueCount == fn->proto->upvalueCount);
  MS_ASSERT(upvalueCount == 0 || upvalues != NULL);
  MS_ASSERT(fn->upvalues == NULL);
  MS_ASSERT(fn->upvalueCount == 0);
  fn->upvalues = upvalues;
  fn->upvalueCount = upvalueCount;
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
      || (args->posLen > 0 && args->pos == NULL)
      || (args->kwLen > 0 && (args->kwNames == NULL || args->kwValues == NULL))) {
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
  int kwSlot = proto->paramCount + (proto->hasVarArgs ? 1 : 0);
  struct MsDict* keywordDict = NULL;
  for (int i = 0; i < args->kwLen; ++i) {
    const struct MsString* name = args->kwNames[i];
    if (name == NULL) {
      return msFunctionRuntimeError(L, "invalid function binding arguments");
    }
    int matched = -1;
    for (int j = 0; j < proto->paramCount; ++j) {
      if (proto->paramNames == NULL || proto->paramNames[j] == NULL) {
        return msFunctionRuntimeError(L, "invalid function parameter names");
      }
      if (msStringEquals(name, proto->paramNames[j])) {
        matched = j;
        break;
      }
    }
    if (matched >= 0) {
      if (filled[matched]) {
        msRaiseTypeError(L, "%s() got multiple values for argument '%s'",
            functionName, msStringData(name));
        return msFunctionErrorResult(L);
      }
      slots[matched] = args->kwValues[i];
      filled[matched] = true;
      continue;
    }
    if (!proto->hasKwArgs) {
      msRaiseTypeError(L, "%s() got an unexpected keyword argument '%s'",
          functionName, msStringData(name));
      return msFunctionErrorResult(L);
    }
    if (keywordDict == NULL) {
      keywordDict = (struct MsDict*)msNewDict(L);
      if (keywordDict == NULL) {
        return msFunctionErrorResult(L);
      }
      slots[kwSlot] = (struct MsObject*)keywordDict;
      keywordDict->entries = msAlloc(sizeof(*keywordDict->entries));
      if (keywordDict->entries == NULL) {
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      keywordDict->capacity = 1;
    }
    MsResult result = msDictSetValue(L, keywordDict, (struct MsObject*)name, args->kwValues[i]);
    if (result != MS_OK) {
      return result;
    }
  }
  if (proto->hasKwArgs && keywordDict == NULL) {
    keywordDict = (struct MsDict*)msNewDict(L);
    if (keywordDict == NULL) {
      return msFunctionErrorResult(L);
    }
    slots[kwSlot] = (struct MsObject*)keywordDict;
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
      MsResult result = msListAppendValue(L, list, args->pos[i]);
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
  for (int i = 0; i < fn->upvalueCount; ++i) {
    msUpvalueUnref(fn->upvalues[i]);
  }
  msFree(fn->upvalues);
  fn->upvalues = NULL;
  fn->upvalueCount = 0;
}
