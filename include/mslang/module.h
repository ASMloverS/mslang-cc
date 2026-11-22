#ifndef MSLANG_INCLUDE_MSLANG_MODULE_H_
#define MSLANG_INCLUDE_MSLANG_MODULE_H_

#include <mslang/state.h>

// Calls a C extension function with argc positional arguments. Arguments are rooted for the call; return NULL with an
// error set on L to report failure, and root a returned object before any subsequent allocation by the caller.
typedef MsObject* (*MsCFunction)(MsState* L, int64_t argc, MsObject** argv);

// Describes one C function in a static module method table. name and func must be non-NULL; doc may be NULL.
typedef struct {
  const char* name;
  MsCFunction func;
  const char* doc;
} MsMethodDef;

// Describes a static builtin module. methods is terminated by {NULL, NULL, NULL}; the definition and its strings must
// remain valid for the registration call.
typedef struct {
  const char* name;
  const char* doc;
  const MsMethodDef* methods;
} MsModuleDef;

// Registers a module in L's internal builtin registry. The registry roots the new module and its contents.
// Returns MS_ERROR_RUNTIME and sets an error for invalid definitions or duplicate names, and MS_ERROR_OOM on allocation
// failure. No caller rooting is required after success because the module remains owned by L.
MS_API MsResult msRegisterModule(MsState* L, const MsModuleDef* def);

#endif  // MSLANG_INCLUDE_MSLANG_MODULE_H_
