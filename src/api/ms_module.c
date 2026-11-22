#include <mslang/module.h>

#include "object/ms_dict.h"
#include "object/ms_module.h"
#include "vm/ms_state_internal.h"

MsResult msRegisterModule(MsState* L, const MsModuleDef* def) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (def == NULL || def->name == NULL || def->name[0] == '\0' || def->methods == NULL) {
    msRaiseTypeError(L, "msRegisterModule() requires a module name and method table");
    return MS_ERROR_RUNTIME;
  }
  struct MsObject* existing = msModuleFind(L, def->name);
  if (existing != NULL) {
    msRaiseRuntimeError(L, "module '%s' is already registered", def->name);
    return MS_ERROR_RUNTIME;
  }
  if (msStateErrorResult(L) != MS_OK) {
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* module = msModuleNew(L, def);
  if (module == NULL) {
    return msStateErrorResult(L);
  }
  MsResult result = msGcRootPush(L, module);
  if (result == MS_OK) {
    struct MsModule* internalModule = (struct MsModule*)module;
    result = msDictSetValue(L, (struct MsDict*)L->builtinModules,
        (struct MsObject*)internalModule->name, module);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}
