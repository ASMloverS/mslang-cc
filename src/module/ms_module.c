#include "module/ms_module.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_module.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "platform/ms_path.h"
#include "vm/ms_eval.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"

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
    struct MsObject* error = L->error;
    MsResult errorResult = L->errorResult;
    msStateClearError(L);
    (void)msDictDeleteKey(L, (struct MsDict*)L->modules, internalKey);
    L->error = error;
    L->errorResult = errorResult;
  }
}

struct MsObject* msModulesLookupByName(MsState* L, const char* name) {
  return msModuleRegistryFind(L, name);
}

struct ModuleAttempts {
  char* data;
  size_t len;
  size_t cap;
};

static void moduleRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
}

static MsResult moduleRaiseV(MsState* L, MsExceptionId id, const char* fmt, va_list args) {
  msStateRaiseV(L, "", NULL, fmt, args);
  if (msStateErrorResult(L) == MS_ERROR_OOM) {
    return MS_ERROR_OOM;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* message = L->error;
  if (msGcRootPush(L, message) != MS_OK) {
    return MS_ERROR_OOM;
  }
  msStateClearError(L);
  struct MsCoroutine empty;
  msCoroutineInit(&empty);
  MsResult result = msVmRaiseFmt(L, &empty, id, "%s", msStringData((struct MsString*)message));
  struct MsException* exception = msExceptionFromObject(L, L->error);
  if (exception != NULL) {
    exception->traceback = msNewNil(L);
  }
  msCoroutineDestroy(&empty);
  moduleRestoreRoots(L, rootDepth);
  return result;
}

static MsResult moduleRaise(MsState* L, MsExceptionId id, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  MsResult result = moduleRaiseV(L, id, fmt, args);
  va_end(args);
  return result;
}

static char* moduleStringN(const char* text, size_t len) {
  char* copy = msAlloc(len + 1);
  if (copy != NULL) {
    memcpy(copy, text, len);
    copy[len] = '\0';
  }
  return copy;
}

static bool moduleAttemptsAppend(MsState* L, struct ModuleAttempts* attempts, const char* path) {
  size_t pathLen = strlen(path);
  size_t separatorLen = attempts->len == 0 ? 0 : 2;
  if (attempts->len > SIZE_MAX - pathLen - separatorLen - 1) {
    msStateSetOom(L);
    return false;
  }
  size_t needed = attempts->len + separatorLen + pathLen + 1;
  if (needed > attempts->cap) {
    size_t newCap = attempts->cap == 0 ? 128 : attempts->cap;
    while (newCap < needed) {
      if (newCap > SIZE_MAX / 2) {
        newCap = needed;
        break;
      }
      newCap *= 2;
    }
    char* data = msRealloc(attempts->data, newCap);
    if (data == NULL) {
      msStateSetOom(L);
      return false;
    }
    attempts->data = data;
    attempts->cap = newCap;
  }
  if (separatorLen != 0) {
    memcpy(attempts->data + attempts->len, "; ", separatorLen);
    attempts->len += separatorLen;
  }
  memcpy(attempts->data + attempts->len, path, pathLen + 1);
  attempts->len += pathLen;
  return true;
}

static MsResult moduleTryFile(MsState* L, const char* candidate, struct ModuleAttempts* attempts,
    char** outPath, bool* outFound) {
  if (!moduleAttemptsAppend(L, attempts, candidate)) {
    return msStateErrorResult(L);
  }
  char* normalized = msPathNormalize(candidate);
  if (normalized == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  if (msPathIsFile(normalized)) {
    *outPath = normalized;
    *outFound = true;
  } else {
    msFree(normalized);
  }
  return MS_OK;
}

static MsResult moduleTryBase(MsState* L, const char* base, struct ModuleAttempts* attempts,
    char** outPath, bool* outFound) {
  size_t len = strlen(base);
  char* file = msAlloc(len + 4);
  if (file == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  memcpy(file, base, len);
  memcpy(file + len, ".ms", 4);
  MsResult result = moduleTryFile(L, file, attempts, outPath, outFound);
  msFree(file);
  if (result != MS_OK || *outFound) {
    return result;
  }
  char* package = msPathJoin(base, "__init__.ms");
  if (package == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  result = moduleTryFile(L, package, attempts, outPath, outFound);
  msFree(package);
  return result;
}

static MsResult moduleTryDirectory(MsState* L, const char* dir, const char* path,
    struct ModuleAttempts* attempts, char** outPath, bool* outFound) {
  char* base = msPathJoin(dir, path);
  if (base == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  MsResult result = moduleTryBase(L, base, attempts, outPath, outFound);
  msFree(base);
  return result;
}

static MsResult moduleTryMsPath(MsState* L, const char* path, struct ModuleAttempts* attempts,
    char** outPath, bool* outFound) {
  const char* environment = getenv("MS_PATH");
  if (environment == NULL) {
    return MS_OK;
  }
  char* directories = moduleStringN(environment, strlen(environment));
  if (directories == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  char separator = msPathListSeparator();
  char* cursor = directories;
  MsResult result = MS_OK;
  while (!*outFound) {
    char* end = strchr(cursor, separator);
    size_t len = end == NULL ? strlen(cursor) : (size_t)(end - cursor);
    if (len > 0) {
      char saved = cursor[len];
      cursor[len] = '\0';
      result = moduleTryDirectory(L, cursor, path, attempts, outPath, outFound);
      cursor[len] = saved;
      if (result != MS_OK) {
        break;
      }
    }
    if (end == NULL) {
      break;
    }
    cursor = end + 1;
  }
  msFree(directories);
  return result;
}

static MsResult moduleTryInstallLib(MsState* L, const char* path, struct ModuleAttempts* attempts,
    char** outPath, bool* outFound) {
  char* exeDir = msPathExeDir();
  if (exeDir == NULL) {
    return MS_OK;
  }
  char* installDir = msPathDirName(exeDir);
  msFree(exeDir);
  if (installDir == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  char* libDir = msPathJoin(installDir, "lib");
  msFree(installDir);
  if (libDir == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  MsResult result = moduleTryDirectory(L, libDir, path, attempts, outPath, outFound);
  msFree(libDir);
  return result;
}

static bool moduleTryNativeLibrary(MsState* L, const char* path, char** outPath) {
  (void)L;
  (void)path;
  (void)outPath;
  // Task 33 appends native-library candidates after all script candidates miss.
  return false;
}

static bool moduleIsRelativePath(const char* path) {
  return (path[0] == '.' && (path[1] == '/' || path[1] == '\\'))
      || (path[0] == '.' && path[1] == '.' && (path[2] == '/' || path[2] == '\\'));
}

static MsResult moduleResolveFile(MsState* L, const char* path, const char* importerDir,
    char** outPath) {
  *outPath = NULL;
  bool found = false;
  struct ModuleAttempts attempts = {0};
  MsResult result = MS_OK;
  if (moduleIsRelativePath(path)) {
    if (importerDir == NULL) {
      moduleRaise(L, MS_EXC_IMPORT_ERROR, "relative import '%s' has no importing file directory", path);
      result = msStateErrorResult(L);
    } else {
      result = moduleTryDirectory(L, importerDir, path, &attempts, outPath, &found);
    }
  } else {
    result = moduleTryMsPath(L, path, &attempts, outPath, &found);
    if (result == MS_OK && !found) {
      result = moduleTryInstallLib(L, path, &attempts, outPath, &found);
    }
  }
  if (result == MS_OK && !found && moduleTryNativeLibrary(L, path, outPath)) {
    found = *outPath != NULL;
  }
  if (result == MS_OK && !found) {
    moduleRaise(L, MS_EXC_IMPORT_ERROR, "cannot import '%s'; tried: %s", path,
        attempts.data == NULL ? "<no search directories>" : attempts.data);
    result = msStateErrorResult(L);
  }
  msFree(attempts.data);
  return result;
}

static char* modulePathKey(const char* path) {
  return moduleStringN(path, strlen(path));
}

static struct MsObject* moduleNew(MsState* L, const char* name, const char* filePath) {
  static const MsMethodDef methods[] = {
      {NULL, NULL, NULL},
  };
  const MsModuleDef def = {
      .name = name,
      .doc = NULL,
      .methods = methods,
  };
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* object = msModuleNew(L, &def);
  if (object == NULL) {
    return NULL;
  }
  MsResult result = msGcRootPush(L, object);
  if (result == MS_OK && filePath != NULL) {
    struct MsObject* file = msNewStringN(L, filePath, strlen(filePath));
    if (file == NULL) {
      result = msStateErrorResult(L);
    } else {
      result = msGcRootPush(L, file);
      if (result == MS_OK) {
        result = msModuleSetAttr(L, (struct MsModule*)object, "__file__", file);
      }
    }
  }
  moduleRestoreRoots(L, rootDepth);
  return result == MS_OK ? object : NULL;
}

struct MsObject* msModulesNewMain(MsState* L, const char* scriptPath) {
  if (L == NULL) {
    return NULL;
  }
  char* normalized = NULL;
  if (scriptPath != NULL) {
    normalized = msPathNormalize(scriptPath);
    if (normalized == NULL) {
      msStateSetOom(L);
      return NULL;
    }
  }
  struct MsObject* module = moduleNew(L, "__main__", normalized);
  msFree(normalized);
  return module;
}

MsResult msModulesExecFile(MsState* L, struct MsObject* module, const char* filePath) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (module == NULL || msObjectTag(module) != MS_TYPE_MODULE || filePath == NULL) {
    msRaiseTypeError(L, "module execution requires a module object and file path");
    return msStateErrorResult(L);
  }
  return msEvalFileInModule(L, (struct MsModule*)module, filePath);
}

struct MsObject* msModulesGetAttr(MsState* L, struct MsObject* module, struct MsString* name) {
  if (L == NULL || module == NULL || msObjectTag(module) != MS_TYPE_MODULE || name == NULL) {
    if (L != NULL) {
      msRaiseTypeError(L, "module attribute lookup requires a module and name");
    }
    return NULL;
  }
  struct MsObject* value = msDictGetValue(L, ((struct MsModule*)module)->attrs, (struct MsObject*)name);
  if (value == NULL) {
    moduleRaise(L, MS_EXC_ATTRIBUTE_ERROR, "module '%s' has no attribute '%s'",
        msStringData(((struct MsModule*)module)->name), msStringData(name));
  }
  return value;
}

MsResult msModulesImportPathFrom(MsState* L, const char* path, const char* importerDir,
    struct MsObject** outModule) {
  if (outModule == NULL) {
    return MS_ERROR_RUNTIME;
  }
  *outModule = NULL;
  if (L == NULL || path == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (path[0] == '\0') {
    return moduleRaise(L, MS_EXC_IMPORT_ERROR, "import path must not be empty");
  }
  bool relative = moduleIsRelativePath(path);
  if (!relative) {
    struct MsObject* cached = msModuleRegistryFind(L, path);
    if (cached != NULL) {
      *outModule = cached;
      return MS_OK;
    }
  }
  char* absolutePath = NULL;
  MsResult result = moduleResolveFile(L, path, importerDir, &absolutePath);
  if (result != MS_OK) {
    return result;
  }
  char* pathKey = modulePathKey(absolutePath);
  if (pathKey == NULL) {
    msFree(absolutePath);
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  struct MsObject* cached = msModuleRegistryFind(L, pathKey);
  if (cached != NULL) {
    *outModule = cached;
    msFree(pathKey);
    msFree(absolutePath);
    return MS_OK;
  }

  size_t rootDepth = L->gc.rootCount;
  struct MsObject* module = moduleNew(L, path, absolutePath);
  if (module == NULL) {
    result = msStateErrorResult(L);
  } else {
    result = msGcRootPush(L, module);
  }
  bool nameAdded = false;
  if (result == MS_OK) {
    result = msModuleRegistryAdd(L, pathKey, module);
  }
  if (result == MS_OK) {
    struct MsObject* existingName = msModuleRegistryFind(L, path);
    if (existingName != NULL && relative) {
      result = MS_OK;
    } else {
      result = msModuleRegistryAdd(L, path, module);
      nameAdded = result == MS_OK;
    }
  }
  if (result == MS_OK) {
    result = msModulesExecFile(L, module, absolutePath);
  }
  if (result != MS_OK) {
    msModuleRegistryRemove(L, pathKey);
    if (nameAdded) {
      msModuleRegistryRemove(L, path);
    }
  } else {
    *outModule = module;
  }
  moduleRestoreRoots(L, rootDepth);
  msFree(pathKey);
  msFree(absolutePath);
  return result;
}

MsResult msModulesImportPath(MsState* L, const char* path, struct MsObject** outModule) {
  return msModulesImportPathFrom(L, path, NULL, outModule);
}
