#ifndef MSLANG_STDLIB_FMT_MS_MOD_FMT_H_
#define MSLANG_STDLIB_FMT_MS_MOD_FMT_H_

#include <mslang/module.h>
#include <mslang/state.h>

const MsModuleDef* mslangInit_fmt(void);
MsResult msFmtRegister(MsState* L);

#endif  // MSLANG_STDLIB_FMT_MS_MOD_FMT_H_
