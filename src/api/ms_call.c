#include <mslang/call.h>

#include <limits.h>
#include <stddef.h>

#include "object/ms_class.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"

static void msCallRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static MsResult msCallPublicName(MsState* L, const char* name, struct MsString** out) {
  MsResult result = msVmRootPush(L, msNewNil(L));
  if (result != MS_OK) {
    return result;
  }
  if (name == NULL) {
    msRaiseRuntimeError(L, "attribute name must not be null");
    return msStateErrorResult(L);
  }
  *out = msStringFromCStr(&L->heap, name);
  if (*out == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  L->gc.roots[L->gc.rootCount - 1] = (struct MsObject*)*out;
  return MS_OK;
}

static bool msCallValidateArgs(MsState* L, const char* operation, int64_t argc, MsObject** argv) {
  if (argc < 0 || argc > INT_MAX) {
    msRaiseTypeError(L, "%s() argument count is out of range", operation);
    return false;
  }
  if (argc > 0 && argv == NULL) {
    msRaiseTypeError(L, "%s() argv must not be null when arguments are present", operation);
    return false;
  }
  for (int64_t i = 0; i < argc; ++i) {
    if (argv[i] == NULL) {
      msRaiseTypeError(L, "%s() arguments must not be null", operation);
      return false;
    }
  }
  return true;
}

static bool msCallRootArgs(MsState* L, int64_t argc, MsObject** argv) {
  for (int64_t i = 0; i < argc; ++i) {
    if (msVmRootPush(L, argv[i]) != MS_OK) {
      return false;
    }
  }
  return true;
}

static MsObject* msCallInvoke(MsState* L, MsObject* callable, int64_t argc, MsObject** argv) {
  struct MsCallArgs args = {.pos = argv, .posLen = (int)argc};
  struct MsObject* result = NULL;
  MsResult status = msVmCallObject(L, &L->main, callable, &args, &result);
  return status == MS_OK ? result : NULL;
}

MsObject* msCallObject(MsState* L, MsObject* callable, int64_t argc, MsObject** argv) {
  if (L == NULL) {
    return NULL;
  }
  if (callable == NULL) {
    msRaiseTypeError(L, "msCallObject() callable must not be null");
    return NULL;
  }
  if (!msCallValidateArgs(L, "msCallObject", argc, argv)) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, callable) != MS_OK || !msCallRootArgs(L, argc, argv)) {
    msCallRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsObject* result = msCallInvoke(L, callable, argc, argv);
  msCallRestoreRoots(L, rootDepth);
  return result;
}

MsObject* msCallMethod(MsState* L, MsObject* obj, const char* method, int64_t argc, MsObject** argv) {
  if (L == NULL) {
    return NULL;
  }
  if (obj == NULL || method == NULL) {
    msRaiseTypeError(L, "msCallMethod() object and method must not be null");
    return NULL;
  }
  if (!msCallValidateArgs(L, "msCallMethod", argc, argv)) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, obj) != MS_OK || !msCallRootArgs(L, argc, argv)) {
    msCallRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsObject* callable = msGetAttr(L, obj, method);
  if (callable == NULL || msVmRootPush(L, callable) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsObject* result = msCallInvoke(L, callable, argc, argv);
  msCallRestoreRoots(L, rootDepth);
  return result;
}

MsObject* msGetAttr(MsState* L, MsObject* obj, const char* name) {
  if (L == NULL) {
    return NULL;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, obj) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return NULL;
  }
  struct MsString* string = NULL;
  if (msCallPublicName(L, name, &string) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsObject* value = msObjGetAttr(L, obj, string);
  msCallRestoreRoots(L, rootDepth);
  return value;
}

void msSetAttr(MsState* L, MsObject* obj, const char* name, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (obj == NULL || value == NULL) {
    msRaiseRuntimeError(L, "attribute object and value must not be null");
    return;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, obj) != MS_OK || msVmRootPush(L, value) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return;
  }
  struct MsString* string = NULL;
  if (msCallPublicName(L, name, &string) == MS_OK) {
    msObjSetAttr(L, obj, string, value);
  }
  msCallRestoreRoots(L, rootDepth);
}

bool msHasAttr(MsState* L, MsObject* obj, const char* name) {
  if (L == NULL) {
    return false;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return false;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, obj) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return false;
  }
  struct MsString* string = NULL;
  if (msCallPublicName(L, name, &string) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return false;
  }
  bool found = msObjHasAttr(L, obj, string);
  msCallRestoreRoots(L, rootDepth);
  return found;
}

void msDelAttr(MsState* L, MsObject* obj, const char* name) {
  if (L == NULL) {
    return;
  }
  if (obj == NULL) {
    msRaiseRuntimeError(L, "attribute object must not be null");
    return;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, obj) != MS_OK) {
    msCallRestoreRoots(L, rootDepth);
    return;
  }
  struct MsString* string = NULL;
  if (msCallPublicName(L, name, &string) == MS_OK) {
    msObjDelAttr(L, obj, string);
  }
  msCallRestoreRoots(L, rootDepth);
}
