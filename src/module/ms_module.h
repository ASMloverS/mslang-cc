#ifndef MSLANG_SRC_MODULE_MS_MODULE_H_
#define MSLANG_SRC_MODULE_MS_MODULE_H_

#include <mslang/error.h>
#include <mslang/state.h>

struct MsString;

MsObject* msModuleRegistryFind(MsState* L, const char* key);
MsResult msModuleRegistryAdd(MsState* L, const char* key, MsObject* module);
void msModuleRegistryRemove(MsState* L, const char* key);
MsObject* msModulesLookupByName(MsState* L, const char* name);
MsObject* msModulesGetAttr(MsState* L, MsObject* module, struct MsString* name);
MsResult msModulesImportPathFrom(MsState* L, const char* path, const char* importerDir, MsObject** outModule);
MsResult msModulesImportPath(MsState* L, const char* path, MsObject** outModule);
MsResult msModulesExecFile(MsState* L, MsObject* module, const char* filePath);
MsObject* msModulesNewMain(MsState* L, const char* scriptPath);

#endif  // MSLANG_SRC_MODULE_MS_MODULE_H_
