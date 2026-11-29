#include "object/ms_module.h"

#include <stddef.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static void msModuleRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
}

static bool msModuleValidateDef(MsState* L, const MsModuleDef* def) {
  if (def == NULL || def->name == NULL || def->name[0] == '\0' || def->methods == NULL) {
    msRaiseTypeError(L, "module definition requires a name and method table");
    return false;
  }
  for (size_t i = 0;; ++i) {
    const MsMethodDef* method = &def->methods[i];
    if (method->name == NULL) {
      if (method->func != NULL || method->doc != NULL) {
        msRaiseTypeError(L, "module method table has a malformed sentinel");
        return false;
      }
      return true;
    }
    if (method->name[0] == '\0' || method->func == NULL) {
      msRaiseTypeError(L, "module methods require a name and function");
      return false;
    }
  }
}

MsResult msModuleSetAttr(MsState* L, struct MsModule* module, const char* name,
    struct MsObject* value) {
  size_t rootDepth = L->gc.rootCount;
  struct MsString* key = msStringFromCStr(&L->heap, name);
  if (key == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  MsResult result = msGcRootPush(L, (struct MsObject*)key);
  if (result == MS_OK) {
    result = msDictSetValue(L, module->attrs, (struct MsObject*)key, value);
  }
  msModuleRestoreRoots(L, rootDepth);
  return result;
}

struct MsObject* msModuleNew(MsState* L, const MsModuleDef* def) {
  if (L == NULL) {
    return NULL;
  }
  if (!msModuleValidateDef(L, def)) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsModule* module = (struct MsModule*)msObjectAlloc(&L->heap, MS_TYPE_MODULE, sizeof(*module));
  if (module == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  module->name = NULL;
  module->attrs = NULL;
  if (msGcRootPush(L, (struct MsObject*)module) != MS_OK) {
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  module->name = msStringFromCStr(&L->heap, def->name);
  if (module->name == NULL) {
    msStateSetOom(L);
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  if (msGcRootPush(L, (struct MsObject*)module->name) != MS_OK) {
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  module->attrs = (struct MsDict*)msNewDict(L);
  if (module->attrs == NULL) {
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  if (msGcRootPush(L, (struct MsObject*)module->attrs) != MS_OK) {
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsResult result = msModuleSetAttr(L, module, "__name__", (struct MsObject*)module->name);
  struct MsObject* doc = NULL;
  if (result == MS_OK) {
    doc = def->doc == NULL ? msNewNil(L) : msNewStringN(L, def->doc, strlen(def->doc));
    if (doc == NULL) {
      result = msStateErrorResult(L);
    } else {
      result = msGcRootPush(L, doc);
    }
  }
  if (result == MS_OK) {
    result = msModuleSetAttr(L, module, "__doc__", doc);
  }
  if (result == MS_OK) {
    result = msModuleSetAttr(L, module, "__file__", msNewNil(L));
  }
  for (size_t i = 0; result == MS_OK && def->methods[i].name != NULL; ++i) {
    struct MsString* name = msStringFromCStr(&L->heap, def->methods[i].name);
    if (name == NULL) {
      msStateSetOom(L);
      result = msStateErrorResult(L);
      break;
    }
    result = msGcRootPush(L, (struct MsObject*)name);
    if (result != MS_OK) {
      break;
    }
    struct MsObject* function = msNewCFunction(L, name, def->methods[i].func);
    if (function == NULL) {
      result = msStateErrorResult(L);
      break;
    }
    result = msGcRootPush(L, function);
    if (result == MS_OK) {
      result = msDictSetValue(L, module->attrs, (struct MsObject*)name, function);
    }
  }
  msModuleRestoreRoots(L, rootDepth);
  return result == MS_OK ? (struct MsObject*)module : NULL;
}

struct MsObject* msModuleFind(MsState* L, const char* name) {
  if (L == NULL || name == NULL || L->modules == NULL) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsString* key = msStringFromCStr(&L->heap, name);
  if (key == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  if (msGcRootPush(L, (struct MsObject*)key) != MS_OK) {
    msModuleRestoreRoots(L, rootDepth);
    return NULL;
  }
  struct MsObject* module = msDictGetValue(L, (struct MsDict*)L->modules, (struct MsObject*)key);
  msModuleRestoreRoots(L, rootDepth);
  return module;
}
