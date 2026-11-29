#ifndef MSLANG_SRC_VM_MS_EVAL_H_
#define MSLANG_SRC_VM_MS_EVAL_H_

#include <mslang/error.h>
#include <mslang/state.h>

struct MsModule;

MsResult msEvalFileInModule(MsState* L, struct MsModule* module, const char* filePath);

#endif  // MSLANG_SRC_VM_MS_EVAL_H_
