#include <mslang/state.h>

#include <string.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_list.h"
#include "object/ms_module.h"
#include "object/ms_string.h"
#include "stdlib/ms_stdlib.h"
#include "vm/ms_builtin.h"
#include "vm/ms_state_internal.h"

#define MS_STRINGIFY_IMPL(x) #x
#define MS_STRINGIFY(x) MS_STRINGIFY_IMPL(x)

const char* msVersionString(void) {
  return MS_STRINGIFY(MS_VERSION_MAJOR) "." MS_STRINGIFY(MS_VERSION_MINOR) "." MS_STRINGIFY(MS_VERSION_PATCH);
}

MsState* msNewState(void) {
  MsState* L = msAlloc(sizeof(*L));
  if (L == NULL) {
    return NULL;
  }
  memset(L, 0, sizeof(*L));
  msGcInit(&L->gc);
  if (msHeapInit(L, &L->heap) != MS_OK) {
    msGcDestroy(&L->gc);
    msFree(L);
    return NULL;
  }
  msCoroutineInit(&L->main);
  L->initName = msStringFromCStr(&L->heap, "__init__");
  if (L->initName == NULL) {
    msStateSetOom(L);
  } else {
    L->modules = msNewDict(L);
    if (L->errorResult == MS_OK) {
      L->cTypes = msNewList(L, 0);
    }
    if (L->errorResult == MS_OK) {
      (void)msExceptionInitTypes(L);
    }
    if (L->errorResult == MS_OK) {
      msBuiltinRegisterAll(L);
    }
    if (L->errorResult == MS_OK) {
      (void)msStdlibRegisterAll(L);
    }
  }
  if (L->errorResult != MS_OK) {
    msCloseState(L);
    return NULL;
  }
  MS_ASSERT(L->gc.rootCount == 0);
  msFree(L->gc.roots);
  L->gc.roots = NULL;
  L->gc.rootCapacity = 0;
  return L;
}

MsState* msNewStateWithConfig(const MsConfig* config) {
  MsState* L = msNewState();
  if (L != NULL && config != NULL && config->gcThresholdBytes > 0) {
    L->gc.thresholdBytes = (size_t)config->gcThresholdBytes;
  }
  return L;
}

void msCloseState(MsState* L) {
  if (L == NULL) {
    return;
  }
  msCoroutineDestroy(&L->main);
  msFree(L->globals);
  msGcFreeAllObjects(L);
  msGcDestroy(&L->gc);
  msHeapDestroy(&L->heap);
  msFree(L);
}

MsResult msEvalStringAs(MsState* L, const char* source, const char* chunkName) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (source == NULL || chunkName == NULL) {
    msRaiseRuntimeError(L, "msEvalStringAs() requires source and chunk name");
    return MS_ERROR_RUNTIME;
  }
  return msEvalSource(L, source, strlen(source), chunkName);
}

MsResult msEvalString(MsState* L, const char* source) {
  return msEvalStringAs(L, source, "<string>");
}

static void msStateRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
}

MsObject* msGetGlobal(MsState* L, const char* name) {
  if (L == NULL) {
    return NULL;
  }
  if (name == NULL) {
    msRaiseTypeError(L, "msGetGlobal() name must not be null");
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsString* internalName = msStringFromCStr(&L->heap, name);
  if (internalName == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  if (msGcRootPush(L, (struct MsObject*)internalName) != MS_OK) {
    msStateRestoreRoots(L, rootDepth);
    return NULL;
  }
  struct MsObject* value = NULL;
  if (L->mainModule != NULL) {
    value = msDictGetValue(L, ((struct MsModule*)L->mainModule)->attrs, (struct MsObject*)internalName);
  }
  if (value == NULL) {
    value = msStateGetGlobal(L, internalName);
  }
  if (value == NULL) {
    value = msNewNil(L);
  }
  msStateRestoreRoots(L, rootDepth);
  return value;
}

void msSetGlobal(MsState* L, const char* name, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (name == NULL || value == NULL) {
    msRaiseTypeError(L, "msSetGlobal() name and value must not be null");
    return;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msGcRootPush(L, value) != MS_OK) {
    return;
  }
  struct MsString* internalName = msStringFromCStr(&L->heap, name);
  if (internalName == NULL) {
    msStateSetOom(L);
    msStateRestoreRoots(L, rootDepth);
    return;
  }
  if (msGcRootPush(L, (struct MsObject*)internalName) == MS_OK) {
    if (L->mainModule != NULL) {
      (void)msDictSetValue(L, ((struct MsModule*)L->mainModule)->attrs, (struct MsObject*)internalName, value);
    } else {
      (void)msStateSetGlobal(L, internalName, value);
    }
  }
  msStateRestoreRoots(L, rootDepth);
}
