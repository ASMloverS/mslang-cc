#ifndef MSLANG_SRC_COMPILER_MS_COMPILER_H_
#define MSLANG_SRC_COMPILER_MS_COMPILER_H_

#include <stdint.h>

#include <mslang/error.h>

#include "core/ms_diag.h"
#include "vm/ms_opcode.h"

struct MsAst;
struct MsFuncCtx;
struct MsHeap;
struct MsObject;
struct MsProto;
struct MsState;

#define MS_COMPILER_MAX_NODE_DEPTH 512

typedef enum {
  MS_COMPILE_DEFAULT = 0,
  MS_COMPILE_REPL = 1u << 0
} MsCompileFlags;

struct MsCompiler {
  struct MsHeap* heap;
  struct MsState* state;
  struct MsDiagList* diags;
  const char* sourceFile;
  uint32_t flags;
  struct MsFuncCtx* fn;
  int nodeDepth;
  MsResult sticky;
};

void msCompilerInit(struct MsCompiler* c, struct MsHeap* heap, struct MsDiagList* diags,
    const char* sourceFile, uint32_t flags);
void msCompilerSetState(struct MsCompiler* c, struct MsState* state);
void msCompilerDestroy(struct MsCompiler* c);
MsResult msCompilerCompile(struct MsCompiler* c, const struct MsAst* root, struct MsProto** out);

void msCompilerCompileExpr(struct MsCompiler* c, const struct MsAst* node);
int msCompilerEmitABC(struct MsCompiler* c, MsOpCode op, uint8_t a, uint16_t bx, int stackDelta);
void msCompilerEmitConstObject(struct MsCompiler* c, struct MsObject* value);
void msCompilerFail(struct MsCompiler* c, const struct MsAst* node,
    MsResult result, uint32_t code, const char* message);
void msCompilerSetSourceNode(struct MsCompiler* c, const struct MsAst* node);

#endif  // MSLANG_SRC_COMPILER_MS_COMPILER_H_
