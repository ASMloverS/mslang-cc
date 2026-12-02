#ifndef MSLANG_SRC_COMPILER_MS_FSTRING_H_
#define MSLANG_SRC_COMPILER_MS_FSTRING_H_

#include <mslang/error.h>

struct MsAst;
struct MsCompiler;

MsResult msFstringCompile(struct MsCompiler* c, const struct MsAst* node);

#endif  // MSLANG_SRC_COMPILER_MS_FSTRING_H_
