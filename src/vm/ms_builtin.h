#ifndef MSLANG_SRC_VM_MS_BUILTIN_H_
#define MSLANG_SRC_VM_MS_BUILTIN_H_

#include <mslang/state.h>

void msBuiltinRegisterAll(MsState* L);
struct MsObject* msObjectStr(MsState* L, struct MsObject* value);
struct MsObject* msObjectRepr(MsState* L, struct MsObject* value);

#endif  // MSLANG_SRC_VM_MS_BUILTIN_H_
