#include "object/ms_ctype.h"

#include <stdalign.h>
#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

struct MsCType* msCTypeFromObject(MsState* L, const struct MsObject* obj) {
  if (L == NULL || obj == NULL || msObjectTag(obj) != MS_TYPE_CLASS
      || obj->header.type != msHeapType(&L->heap, MS_TYPE_C_TYPE)) {
    return NULL;
  }
  return (struct MsCType*)obj;
}

struct MsCType* msCTypeFromInstance(const struct MsObject* instance) {
  if (instance == NULL || msObjectTag(instance) != MS_TYPE_C_TYPE) {
    return NULL;
  }
  return (struct MsCType*)instance->header.type;
}

struct MsCType* msCTypeFind(MsState* L, const char* name) {
  if (L == NULL || name == NULL || L->cTypes == NULL) {
    return NULL;
  }
  const struct MsList* types = (const struct MsList*)L->cTypes;
  for (int64_t i = 0; i < types->len; ++i) {
    struct MsCType* type = msCTypeFromObject(L, types->items[i]);
    if (type != NULL && strcmp(msStringData(type->name), name) == 0) {
      return type;
    }
  }
  return NULL;
}

size_t msCInstanceDataOffset(void) {
  const size_t minimumAlignment = 16;
  size_t alignment = alignof(max_align_t) > minimumAlignment ? alignof(max_align_t) : minimumAlignment;
  return (sizeof(struct MsCInstance) + alignment - 1) / alignment * alignment;
}

struct MsObject* msNewCInstance(MsState* L, struct MsCType* type) {
  if (L == NULL || type == NULL) {
    return NULL;
  }
  size_t dataOffset = msCInstanceDataOffset();
  if (type->instanceSize > SIZE_MAX - dataOffset) {
    msStateSetOom(L);
    return NULL;
  }
  size_t size = dataOffset + type->instanceSize;
  struct MsCInstance* instance = (struct MsCInstance*)msObjectAlloc(&L->heap, MS_TYPE_C_TYPE, size);
  if (instance == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  instance->header.type = (struct MsType*)type;
  if (type->instanceSize > 0) {
    memset((unsigned char*)instance + dataOffset, 0, type->instanceSize);
  }
  return (struct MsObject*)instance;
}

void* msCInstanceData(MsObject* instance) {
  MS_ASSERT(instance != NULL && msObjectTag(instance) == MS_TYPE_C_TYPE);
  if (instance == NULL || msObjectTag(instance) != MS_TYPE_C_TYPE) {
    return NULL;
  }
  return (unsigned char*)instance + msCInstanceDataOffset();
}

struct MsObject* msCTypeMethod(MsState* L, struct MsCType* type, const struct MsString* name) {
  if (L == NULL || type == NULL || name == NULL) {
    return NULL;
  }
  return msDictGetValue(L, type->methods, (struct MsObject*)name);
}

static bool msCTypeValidateDef(MsState* L, const MsTypeDef* def) {
  if (def == NULL || def->name == NULL || def->name[0] == '\0') {
    msRaiseTypeError(L, "C type definition requires a name");
    return false;
  }
  if (def->methods == NULL) {
    return true;
  }
  for (size_t i = 0;; ++i) {
    const MsMethodDef* method = &def->methods[i];
    if (method->name == NULL) {
      if (method->func != NULL || method->doc != NULL) {
        msRaiseTypeError(L, "C type method table has a malformed sentinel");
        return false;
      }
      return true;
    }
    if (method->name[0] == '\0' || method->func == NULL) {
      msRaiseTypeError(L, "C type methods require a name and function");
      return false;
    }
  }
}

static void msCTypeRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
}

MsObject* msDefineType(MsState* L, const MsTypeDef* def) {
  if (L == NULL) {
    return NULL;
  }
  if (!msCTypeValidateDef(L, def)) {
    return NULL;
  }
  if (L->cTypes == NULL) {
    msRaiseRuntimeError(L, "C type registry is not initialized");
    return NULL;
  }
  if (msCTypeFind(L, def->name) != NULL) {
    msRaiseRuntimeError(L, "C type '%s' is already registered", def->name);
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsCType* type = (struct MsCType*)msObjectAlloc(&L->heap, MS_TYPE_CLASS, sizeof(*type));
  if (type == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  type->header.type = msHeapType(&L->heap, MS_TYPE_C_TYPE);
  type->name = NULL;
  type->instanceSize = def->instanceSize;
  type->init = def->init;
  type->finalize = def->finalize;
  type->toString = def->toString;
  type->methods = NULL;
  if (msGcRootPush(L, (struct MsObject*)type) != MS_OK) {
    msCTypeRestoreRoots(L, rootDepth);
    return NULL;
  }
  type->name = msStringFromCStr(&L->heap, def->name);
  if (type->name == NULL) {
    msStateSetOom(L);
    msCTypeRestoreRoots(L, rootDepth);
    return NULL;
  }
  type->methods = (struct MsDict*)msNewDict(L);
  if (type->methods == NULL) {
    msCTypeRestoreRoots(L, rootDepth);
    return NULL;
  }
  MsResult result = MS_OK;
  for (size_t i = 0; def->methods != NULL && def->methods[i].name != NULL; ++i) {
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
      result = msDictSetValue(L, type->methods, (struct MsObject*)name, function);
    }
    if (result != MS_OK) {
      break;
    }
  }
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)L->cTypes, (struct MsObject*)type);
  }
  msCTypeRestoreRoots(L, rootDepth);
  return result == MS_OK ? (struct MsObject*)type : NULL;
}
