#include "module/ms_module.h"

#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

static bool moduleRegistryKeyEquals(const struct MsObject* key, const char* text) {
  if (msObjectTag(key) != MS_TYPE_STRING) {
    return false;
  }
  const struct MsString* string = (const struct MsString*)key;
  size_t len = strlen(text);
  return msStringByteLen(string) == len && memcmp(msStringData(string), text, len) == 0;
}

static struct MsObject* moduleRegistryFindKey(MsState* L, const char* key, struct MsObject** outKey) {
  int64_t cursor = 0;
  struct MsObject* candidate = NULL;
  struct MsObject* module = NULL;
  while (msDictNext((struct MsDict*)L->modules, &cursor, &candidate, &module)) {
    if (moduleRegistryKeyEquals(candidate, key)) {
      if (outKey != NULL) {
        *outKey = candidate;
      }
      return module;
    }
  }
  return NULL;
}

struct MsObject* msModuleRegistryFind(MsState* L, const char* key) {
  if (L == NULL || key == NULL || L->modules == NULL) {
    return NULL;
  }
  return moduleRegistryFindKey(L, key, NULL);
}

MsResult msModuleRegistryAdd(MsState* L, const char* key, struct MsObject* module) {
  if (L == NULL || key == NULL || key[0] == '\0' || module == NULL || msObjectTag(module) != MS_TYPE_MODULE) {
    if (L != NULL) {
      msRaiseTypeError(L, "module registry requires a non-empty key and module object");
      return msStateErrorResult(L);
    }
    return MS_ERROR_RUNTIME;
  }
  struct MsObject* existing = msModuleRegistryFind(L, key);
  if (existing != NULL) {
    if (existing == module) {
      return MS_OK;
    }
    msRaiseRuntimeError(L, "module registry key '%s' is already bound", key);
    return msStateErrorResult(L);
  }
  struct MsString* name = msStringFromCStr(&L->heap, key);
  if (name == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msGcRootPush(L, (struct MsObject*)name);
  if (result == MS_OK) {
    result = msDictSetValue(L, (struct MsDict*)L->modules, (struct MsObject*)name, module);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}

void msModuleRegistryRemove(MsState* L, const char* key) {
  if (L == NULL || key == NULL || L->modules == NULL) {
    return;
  }
  struct MsObject* internalKey = NULL;
  (void)moduleRegistryFindKey(L, key, &internalKey);
  if (internalKey != NULL) {
    (void)msDictDeleteKey(L, (struct MsDict*)L->modules, internalKey);
  }
}

struct MsObject* msModulesLookupByName(MsState* L, const char* name) {
  return msModuleRegistryFind(L, name);
}
