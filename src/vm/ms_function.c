#include "vm/ms_function.h"

#include "core/ms_common.h"
#include "core/ms_memory.h"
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
