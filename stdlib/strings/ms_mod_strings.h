#ifndef MSLANG_STDLIB_STRINGS_MS_MOD_STRINGS_H_
#define MSLANG_STDLIB_STRINGS_MS_MOD_STRINGS_H_

#include <mslang/module.h>
#include <mslang/state.h>

const MsModuleDef* mslangInit_strings(void);
MsResult msStringsRegister(MsState* L);

#endif  // MSLANG_STDLIB_STRINGS_MS_MOD_STRINGS_H_
