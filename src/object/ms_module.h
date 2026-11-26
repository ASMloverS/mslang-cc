#ifndef MSLANG_SRC_OBJECT_MS_MODULE_H_
#define MSLANG_SRC_OBJECT_MS_MODULE_H_

#include <mslang/module.h>

#include "object/ms_object.h"

struct MsDict;
struct MsString;

struct MsModule {
  struct MsObjectHeader header;
  struct MsString* name;
  struct MsDict* attrs;
};

MsResult msModuleSetAttr(MsState* L, struct MsModule* module, const char* name, struct MsObject* value);
struct MsObject* msModuleNew(MsState* L, const MsModuleDef* def);
struct MsObject* msModuleFind(MsState* L, const char* name);

#endif  // MSLANG_SRC_OBJECT_MS_MODULE_H_
