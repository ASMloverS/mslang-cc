#include "compiler/ms_compiler.h"

#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "compiler/ms_fstring.h"
#include "compiler/ms_scope.h"
#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "object/ms_bigint.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "parser/ms_ast.h"
#include "vm/ms_opcode.h"
#include "vm/ms_proto.h"
#include "vm/ms_state_internal.h"

#define MS_COMPILER_LOOP_INIT_CAP 8

struct MsGlobalDecl {
  struct MsGlobalDecl* next;
  struct MsString* name;
};

struct MsJumpPatchList {
  int* pcs;
  int count;
  int cap;
};

struct MsLoopContext {
  int loopHead;
  struct MsJumpPatchList breaks;
  struct MsJumpPatchList continues;
  bool continueIsHead;
  int scopeDepth;
  int breakScopeDepth;
};

typedef enum {
  MS_CONTROL_RETURN,
  MS_CONTROL_BREAK,
  MS_CONTROL_CONTINUE
} MsControlKind;

struct MsControlCompletion {
  struct MsControlCompletion* next;
  MsControlKind kind;
  int jumpPc;
  int valueSlot;
  int loopIndex;
  int closeCount;
  int closeSlots[MS_SCOPE_MAX_DEPTH];
};

struct MsTryContext {
  struct MsTryContext* parent;
  const struct MsAst* finallyBlock;
  struct MsControlCompletion* completions;
  int returnSlot;
  int exitSlot;
  bool disabled;
};

struct MsFuncCtx {
  struct MsFuncCtx* parent;
  struct MsProtoBuilder builder;
  const struct MsAst* funcNode;
  const struct MsAst* currentNode;
  struct MsScopeCtx scope;
  struct MsUpvalueDesc upvalues[MS_SCOPE_MAX_LOCALS];
  int upvalueCount;
  struct MsGlobalDecl* pendingGlobalDecls;
  struct MsLoopContext* loops;
  int loopDepth;
  int loopCap;
  struct MsTryContext* tryContext;
  int stackDepth;
  int stackMax;
  bool isModule;
  bool isAsync;
  bool isInstanceMethod;
  bool replPrint;
};

static void msCompilerReport(struct MsCompiler* c, const struct MsAst* node,
    uint32_t code, const char* message) {
  if (c->sticky == MS_ERROR_OOM) {
    return;
  }
  uint32_t line = node != NULL ? node->line : 0;
  uint32_t column = node != NULL ? node->column : 0;
  bool reported = msDiagReport(c->diags, line, column, code, "%s", message);
  if ((!reported || msDiagListIsFull(c->diags)) && c->sticky == MS_OK) {
    c->sticky = MS_ERROR_SYNTAX;
  }
}

void msCompilerFail(struct MsCompiler* c, const struct MsAst* node,
    MsResult result, uint32_t code, const char* message) {
  if (c->sticky != MS_OK) {
    return;
  }
  msCompilerReport(c, node, code, message);
  c->sticky = result;
}

static void msCompilerFailName(struct MsCompiler* c, const struct MsAst* node,
    MsResult result, uint32_t code, const char* format, const struct MsString* name) {
  if (c->sticky != MS_OK) {
    return;
  }
  uint32_t line = node != NULL ? node->line : 0;
  uint32_t column = node != NULL ? node->column : 0;
  msDiagReport(c->diags, line, column, code, format, msStringData(name));
  c->sticky = result;
}

static void msCompilerSyncBuilder(struct MsCompiler* c) {
  MsResult result = c->fn->builder.error;
  if (result == MS_ERROR_OOM) {
    msCompilerFail(c, c->fn->currentNode, result, 0, "out of memory");
  } else if (result != MS_OK) {
    msCompilerFail(c, c->fn->currentNode, result, 309, "proto size limit exceeded");
  }
}

int msCompilerEmitABC(struct MsCompiler* c, MsOpCode op, uint8_t a,
    uint16_t bx, int stackDelta) {
  if (c->sticky != MS_OK) {
    return -1;
  }
  int pc = msProtoEmitABC(&c->fn->builder, op, a, bx);
  if (pc < 0) {
    msCompilerSyncBuilder(c);
    return -1;
  }
  c->fn->stackDepth += stackDelta;
  MS_ASSERT(c->fn->stackDepth >= 0);
  if (c->fn->stackDepth > c->fn->stackMax) {
    c->fn->stackMax = c->fn->stackDepth;
  }
  return pc;
}

static int msCompilerCurrentPc(const struct MsCompiler* c) {
  return c->fn->builder.proto.codeLen;
}

static int msCompilerEmitJumpPlaceholder(struct MsCompiler* c, MsOpCode op) {
  if (c->sticky != MS_OK) {
    return -1;
  }
  int pc = msProtoEmitSAx(&c->fn->builder, op, 0);
  if (pc < 0) {
    msCompilerSyncBuilder(c);
    return -1;
  }
  c->fn->stackDepth += op == MS_OP_ITER_NEXT ? 1 : op == MS_OP_JUMP ? 0 : -1;
  MS_ASSERT(c->fn->stackDepth >= 0);
  return pc;
}

static void msCompilerPatchToCurrent(struct MsCompiler* c, int jumpPc, int expectedStackDepth) {
  if (jumpPc < 0 || c->sticky != MS_OK) {
    return;
  }
  struct MsFuncCtx* fn = c->fn;
  MS_ASSERT(fn->stackDepth == expectedStackDepth);
  MS_UNUSED(expectedStackDepth);
  int target = msCompilerCurrentPc(c);
  uint32_t* instruction = &fn->builder.proto.code[jumpPc];
  if (msOpDecodeOp(*instruction) == MS_OP_JUMP && target == jumpPc + 1) {
    *instruction = msOpEncodeABC(MS_OP_NOP, 0, 0);
    return;
  }
  MsResult result = msProtoPatchSAx(&fn->builder, jumpPc, target - (jumpPc + 1));
  if (result != MS_OK) {
    msCompilerSyncBuilder(c);
  }
}

static void msCompilerEmitBackEdge(struct MsCompiler* c, int targetPc) {
  int jumpPc = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
  if (jumpPc < 0 || c->sticky != MS_OK) {
    return;
  }
  MsResult result = msProtoPatchSAx(&c->fn->builder, jumpPc, targetPc - (jumpPc + 1));
  if (result != MS_OK) {
    msCompilerSyncBuilder(c);
  }
}

static void msCompilerPatchListDestroy(struct MsJumpPatchList* list) {
  msFree(list->pcs);
  memset(list, 0, sizeof(*list));
}

static bool msCompilerPatchListAppend(struct MsCompiler* c, struct MsJumpPatchList* list, int pc) {
  if (pc < 0 || c->sticky != MS_OK) {
    return false;
  }
  if (list->count == list->cap) {
    if (list->cap > INT_MAX / 2) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    int newCap = list->cap == 0 ? MS_COMPILER_LOOP_INIT_CAP : list->cap * 2;
    if ((size_t)newCap > SIZE_MAX / sizeof(*list->pcs)) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    int* pcs = msRealloc(list->pcs, (size_t)newCap * sizeof(*pcs));
    if (pcs == NULL) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    list->pcs = pcs;
    list->cap = newCap;
  }
  list->pcs[list->count++] = pc;
  return true;
}

static bool msCompilerLoopEnter(struct MsCompiler* c, int loopHead, bool continueIsHead,
    int breakScopeDepth) {
  struct MsFuncCtx* fn = c->fn;
  if (fn->loopDepth == fn->loopCap) {
    if (fn->loopCap > INT_MAX / 2) {
      msCompilerFail(c, fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    int newCap = fn->loopCap == 0 ? MS_COMPILER_LOOP_INIT_CAP : fn->loopCap * 2;
    if ((size_t)newCap > SIZE_MAX / sizeof(*fn->loops)) {
      msCompilerFail(c, fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    struct MsLoopContext* loops = msRealloc(fn->loops, (size_t)newCap * sizeof(*loops));
    if (loops == NULL) {
      msCompilerFail(c, fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return false;
    }
    fn->loops = loops;
    fn->loopCap = newCap;
  }
  struct MsLoopContext* loop = &fn->loops[fn->loopDepth++];
  memset(loop, 0, sizeof(*loop));
  loop->loopHead = loopHead;
  loop->continueIsHead = continueIsHead;
  loop->scopeDepth = fn->scope.scopeDepth;
  loop->breakScopeDepth = breakScopeDepth;
  return true;
}

static void msCompilerResolveContinues(struct MsCompiler* c, int expectedStackDepth) {
  struct MsLoopContext* loop = &c->fn->loops[c->fn->loopDepth - 1];
  MS_ASSERT(!loop->continueIsHead);
  for (int i = 0; i < loop->continues.count; ++i) {
    msCompilerPatchToCurrent(c, loop->continues.pcs[i], expectedStackDepth);
  }
  msCompilerPatchListDestroy(&loop->continues);
}

static void msCompilerLoopLeave(struct MsCompiler* c, int exitJump, int expectedStackDepth) {
  struct MsFuncCtx* fn = c->fn;
  MS_ASSERT(fn->loopDepth > 0);
  struct MsLoopContext* loop = &fn->loops[fn->loopDepth - 1];
  MS_ASSERT(loop->continues.count == 0);
  if (exitJump >= 0) {
    msCompilerPatchToCurrent(c, exitJump, expectedStackDepth);
  }
  for (int i = 0; i < loop->breaks.count; ++i) {
    msCompilerPatchToCurrent(c, loop->breaks.pcs[i], expectedStackDepth);
  }
  msCompilerPatchListDestroy(&loop->breaks);
  msCompilerPatchListDestroy(&loop->continues);
  --fn->loopDepth;
}

static void msCompilerEmitCloseUpvalsToDepth(struct MsCompiler* c, int targetDepth) {
  for (int depth = c->fn->scope.scopeDepth; depth > targetDepth; --depth) {
    int capturedBase = msScopeCapturedBaseAtDepth(&c->fn->scope, depth);
    if (capturedBase >= 0) {
      msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)capturedBase, 0, 0);
    }
  }
}

static struct MsTryContext* msCompilerFindCleanupFrom(struct MsTryContext* context) {
  for (; context != NULL; context = context->parent) {
    if ((context->finallyBlock != NULL || context->exitSlot >= 0) && !context->disabled) {
      return context;
    }
  }
  return NULL;
}

static bool msCompilerQueueCompletion(struct MsCompiler* c, struct MsTryContext* target,
    const struct MsControlCompletion* completion) {
  struct MsControlCompletion* copy = msAlloc(sizeof(*copy));
  if (copy == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
    return false;
  }
  *copy = *completion;
  copy->next = target->completions;
  target->completions = copy;
  return true;
}

static void msCompilerInitLoopCompletion(struct MsCompiler* c, struct MsControlCompletion* completion,
    MsControlKind kind, int targetDepth) {
  memset(completion, 0, sizeof(*completion));
  completion->kind = kind;
  completion->jumpPc = -1;
  completion->valueSlot = -1;
  completion->loopIndex = c->fn->loopDepth - 1;
  for (int depth = c->fn->scope.scopeDepth; depth > targetDepth; --depth) {
    int capturedBase = msScopeCapturedBaseAtDepth(&c->fn->scope, depth);
    if (capturedBase >= 0) {
      completion->closeSlots[completion->closeCount++] = capturedBase;
    }
  }
}

static void msCompilerCompileBreak(struct MsCompiler* c) {
  MS_ASSERT(c->fn->loopDepth > 0);
  struct MsLoopContext* loop = &c->fn->loops[c->fn->loopDepth - 1];
  struct MsTryContext* cleanupTarget = msCompilerFindCleanupFrom(c->fn->tryContext);
  if (cleanupTarget != NULL) {
    struct MsControlCompletion completion;
    msCompilerInitLoopCompletion(c, &completion, MS_CONTROL_BREAK, loop->breakScopeDepth);
    completion.jumpPc = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    (void)msCompilerQueueCompletion(c, cleanupTarget, &completion);
    return;
  }
  msCompilerEmitCloseUpvalsToDepth(c, loop->breakScopeDepth);
  int jump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
  msCompilerPatchListAppend(c, &loop->breaks, jump);
}

static void msCompilerCompileContinue(struct MsCompiler* c) {
  MS_ASSERT(c->fn->loopDepth > 0);
  struct MsLoopContext* loop = &c->fn->loops[c->fn->loopDepth - 1];
  struct MsTryContext* cleanupTarget = msCompilerFindCleanupFrom(c->fn->tryContext);
  if (cleanupTarget != NULL) {
    struct MsControlCompletion completion;
    msCompilerInitLoopCompletion(c, &completion, MS_CONTROL_CONTINUE, loop->scopeDepth);
    completion.jumpPc = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    (void)msCompilerQueueCompletion(c, cleanupTarget, &completion);
    return;
  }
  msCompilerEmitCloseUpvalsToDepth(c, loop->scopeDepth);
  if (loop->continueIsHead) {
    msCompilerEmitBackEdge(c, loop->loopHead);
  } else {
    int jump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    msCompilerPatchListAppend(c, &loop->continues, jump);
  }
}

static bool msCompilerEnterNode(struct MsCompiler* c, const struct MsAst* node) {
  if (c->sticky != MS_OK) {
    return false;
  }
  if (node == NULL) {
    msCompilerReport(c, NULL, 307, "missing AST node");
    return false;
  }
  ++c->nodeDepth;
  if (c->nodeDepth > MS_COMPILER_MAX_NODE_DEPTH) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 311, "AST nesting depth exceeded");
    --c->nodeDepth;
    return false;
  }
  c->fn->currentNode = node;
  msProtoSetLine(&c->fn->builder, node->line);
  return true;
}

void msCompilerSetSourceNode(struct MsCompiler* c, const struct MsAst* node) {
  if (c->fn == NULL || node == NULL) {
    return;
  }
  c->fn->currentNode = node;
  msProtoSetLine(&c->fn->builder, node->line);
}

static int msCompilerAllocHiddenLocal(struct MsCompiler* c) {
  struct MsFuncCtx* fn = c->fn;
  if (fn->scope.localCount >= MS_SCOPE_MAX_LOCALS) {
    msCompilerFail(c, fn->currentNode, MS_ERROR_SYNTAX, 306, "too many local slots");
    return -1;
  }
  return msScopeAllocHiddenLocal(&fn->scope);
}

static int msCompilerDiscardSlot(struct MsCompiler* c) {
  struct MsScopeBlock* scope = &c->fn->scope.blocks[c->fn->scope.scopeDepth];
  if (scope->discardSlot < 0) {
    scope->discardSlot = msCompilerAllocHiddenLocal(c);
  }
  return scope->discardSlot;
}

static char* msCompilerCleanNumber(struct MsCompiler* c, const struct MsAst* node) {
  size_t len = node->as.literal.length;
  char* clean = msAlloc(len + 1);
  if (clean == NULL) {
    msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
    return NULL;
  }
  size_t out = 0;
  for (size_t i = 0; i < len; ++i) {
    if (node->as.literal.start[i] != '_') {
      clean[out++] = node->as.literal.start[i];
    }
  }
  clean[out] = '\0';
  return clean;
}

static bool msCompilerParseInt(struct MsCompiler* c, const struct MsAst* node,
    bool negate, int64_t* out) {
  char* clean = msCompilerCleanNumber(c, node);
  if (clean == NULL) {
    return false;
  }
  int base = 10;
  char* digits = clean;
  if (clean[0] == '0' && (clean[1] == 'x' || clean[1] == 'X')) {
    base = 16;
    digits += 2;
  } else if (clean[0] == '0' && (clean[1] == 'o' || clean[1] == 'O')) {
    base = 8;
    digits += 2;
  } else if (clean[0] == '0' && (clean[1] == 'b' || clean[1] == 'B')) {
    base = 2;
    digits += 2;
  }
  errno = 0;
  char* end = NULL;
  unsigned long long magnitude = strtoull(digits, &end, base);
  unsigned long long limit = negate ? (unsigned long long)INT64_MAX + 1ULL
                                    : (unsigned long long)INT64_MAX;
  bool ok = end != digits && end != NULL && *end == '\0' && errno != ERANGE && magnitude <= limit;
  if (ok) {
    if (negate && magnitude == (unsigned long long)INT64_MAX + 1ULL) {
      *out = INT64_MIN;
    } else if (negate) {
      *out = -(int64_t)magnitude;
    } else {
      *out = (int64_t)magnitude;
    }
  }
  msFree(clean);
  return ok;
}

static bool msCompilerParseFloat(struct MsCompiler* c, const struct MsAst* node, double* out) {
  char* clean = msCompilerCleanNumber(c, node);
  if (clean == NULL) {
    return false;
  }
  errno = 0;
  char* end = NULL;
  double value = strtod(clean, &end);
  bool ok = end != clean && end != NULL && *end == '\0' && errno != ERANGE;
  if (ok) {
    *out = value;
  }
  msFree(clean);
  return ok;
}

void msCompilerEmitConstObject(struct MsCompiler* c, struct MsObject* value) {
  if (c->sticky != MS_OK) {
    return;
  }
  if (value == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
    return;
  }
  int index = msProtoAddConst(&c->fn->builder, value);
  if (index < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_LOAD_CONST, 0, (uint16_t)index, 1);
}

static void msCompilerEmitIntLiteral(struct MsCompiler* c, const struct MsAst* node) {
  char* clean = msCompilerCleanNumber(c, node);
  if (clean == NULL) {
    return;
  }
  int base = 10;
  char* digits = clean;
  if (clean[0] == '0' && (clean[1] == 'x' || clean[1] == 'X')) {
    base = 16;
    digits += 2;
  } else if (clean[0] == '0' && (clean[1] == 'o' || clean[1] == 'O')) {
    base = 8;
    digits += 2;
  } else if (clean[0] == '0' && (clean[1] == 'b' || clean[1] == 'B')) {
    base = 2;
    digits += 2;
  }
  struct MsObject* value = NULL;
  MsResult result = msBigintParseDigits(c->heap->state, digits, strlen(digits), base, false, &value);
  msFree(clean);
  if (result != MS_OK) {
    if (c->sticky == MS_OK) {
      msCompilerFail(c, node, result, result == MS_ERROR_OOM ? 0 : 308,
          result == MS_ERROR_OOM ? "out of memory" : "invalid integer literal");
    }
    return;
  }
  msCompilerEmitConstObject(c, value);
}

static void msCompilerEmitFloatLiteral(struct MsCompiler* c, const struct MsAst* node) {
  double value;
  if (!msCompilerParseFloat(c, node, &value)) {
    if (c->sticky == MS_OK) {
      msCompilerReport(c, node, 308, "floating literal is out of range");
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    }
    return;
  }
  msCompilerEmitConstObject(c, (struct MsObject*)msFloatNew(c->heap, value));
}

static void msCompilerEmitStringLiteral(struct MsCompiler* c, const struct MsAst* node) {
  const char* body = node->as.literal.start + 1;
  size_t bodyLen = node->as.literal.length - 2;
  if (node->kind == MS_AST_RAW_STRING) {
    msCompilerEmitConstObject(c,
        (struct MsObject*)msStringNew(c->heap, body, bodyLen));
    return;
  }
  char* decoded = NULL;
  size_t decodedLen = 0;
  MsResult result = msLexerUnescape(body, bodyLen, &decoded, &decodedLen);
  if (result != MS_OK) {
    msCompilerFail(c, node, result, result == MS_ERROR_OOM ? 0 : 307,
        result == MS_ERROR_OOM ? "out of memory" : "string decoding failed");
    return;
  }
  struct MsString* value = msStringNew(c->heap, decoded, decodedLen);
  msFree(decoded);
  msCompilerEmitConstObject(c, (struct MsObject*)value);
}

static void msCompilerCompileStmt(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileIf(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileFor(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileAugAssign(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileReturn(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileWithExit(struct MsCompiler* c, int exitSlot);
static void msCompilerBindName(struct MsCompiler* c, const char* start, size_t length,
    const struct MsAst* node);
static void msCompilerCompileFunction(struct MsCompiler* c, const struct MsAst* node);
static void msCompilerCompileClass(struct MsCompiler* c, const struct MsAst* node);
static int msCompilerAttrNameIndex(struct MsCompiler* c, const struct MsAst* node);

static bool msCompilerIntAddOverflows(int64_t a, int64_t b) {
  return (b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b);
}

static bool msCompilerIntSubOverflows(int64_t a, int64_t b) {
  return (b > 0 && a < INT64_MIN + b) || (b < 0 && a > INT64_MAX + b);
}

static bool msCompilerIntMulOverflows(int64_t a, int64_t b) {
  if (a > 0) {
    if (b > 0) {
      return a > INT64_MAX / b;
    }
    return b < INT64_MIN / a;
  }
  if (b > 0) {
    return a < INT64_MIN / b;
  }
  return a != 0 && b < INT64_MAX / a;
}

typedef enum {
  MS_CONST_INT,
  MS_CONST_FLOAT,
  MS_CONST_BOOL,
  MS_CONST_NIL
} MsConstKind;

struct MsConstValue {
  MsConstKind kind;
  int64_t intValue;
  double floatValue;
  bool boolValue;
};

static bool msCompilerConstTruthy(const struct MsConstValue* value) {
  switch (value->kind) {
    case MS_CONST_INT:
      return value->intValue != 0;
    case MS_CONST_FLOAT:
      return value->floatValue != 0.0;
    case MS_CONST_BOOL:
      return value->boolValue;
    case MS_CONST_NIL:
      return false;
    default:
      MS_UNREACHABLE();
#ifndef NDEBUG
      // Debug MS_UNREACHABLE is a plain assert: MSVC still needs a return here
      // (C4715). In release __assume(0) makes it unreachable code (C4702).
      return false;
#endif
  }
}

static bool msCompilerEvalConst(struct MsCompiler* c, const struct MsAst* node,
    int depth, struct MsConstValue* out) {
  if (node == NULL || c->sticky != MS_OK) {
    return false;
  }
  if (depth > 0 && c->nodeDepth + depth > MS_COMPILER_MAX_NODE_DEPTH) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 311, "AST nesting depth exceeded");
    return false;
  }
  if (node->kind == MS_AST_INT) {
    out->kind = MS_CONST_INT;
    return msCompilerParseInt(c, node, false, &out->intValue);
  }
  if (node->kind == MS_AST_FLOAT) {
    out->kind = MS_CONST_FLOAT;
    return msCompilerParseFloat(c, node, &out->floatValue);
  }
  if (node->kind == MS_AST_BOOL) {
    out->kind = MS_CONST_BOOL;
    out->boolValue = node->as.boolLit.value;
    return true;
  }
  if (node->kind == MS_AST_NIL) {
    out->kind = MS_CONST_NIL;
    return true;
  }
  if (node->kind == MS_AST_UNARY) {
    if (node->as.unary.op == MS_TOKEN_MINUS && node->as.unary.operand->kind == MS_AST_INT) {
      if (c->nodeDepth + depth + 1 > MS_COMPILER_MAX_NODE_DEPTH) {
        msCompilerFail(c, node->as.unary.operand, MS_ERROR_SYNTAX, 311, "AST nesting depth exceeded");
        return false;
      }
      out->kind = MS_CONST_INT;
      return msCompilerParseInt(c, node->as.unary.operand, true, &out->intValue);
    }
    struct MsConstValue operand;
    if (!msCompilerEvalConst(c, node->as.unary.operand, depth + 1, &operand)) {
      return false;
    }
    if (node->as.unary.op == MS_TOKEN_KW_NOT) {
      out->kind = MS_CONST_BOOL;
      out->boolValue = !msCompilerConstTruthy(&operand);
      return true;
    }
    if (operand.kind != MS_CONST_INT && operand.kind != MS_CONST_FLOAT) {
      return false;
    }
    if (node->as.unary.op == MS_TOKEN_PLUS) {
      *out = operand;
      if (operand.kind == MS_CONST_FLOAT) {
        out->floatValue = 0.0 + operand.floatValue;
      }
      return true;
    }
    if (node->as.unary.op == MS_TOKEN_TILDE) {
      if (operand.kind != MS_CONST_INT) {
        return false;
      }
      out->kind = MS_CONST_INT;
      out->intValue = ~operand.intValue;
      return true;
    }
    if (node->as.unary.op != MS_TOKEN_MINUS) {
      return false;
    }
    if (operand.kind == MS_CONST_FLOAT) {
      out->kind = MS_CONST_FLOAT;
      out->floatValue = -operand.floatValue;
      return true;
    }
    if (operand.intValue == INT64_MIN) {
      return false;
    }
    out->kind = MS_CONST_INT;
    out->intValue = -operand.intValue;
    return true;
  }
  if (node->kind != MS_AST_BINARY
      || (node->as.binary.op != MS_TOKEN_PLUS && node->as.binary.op != MS_TOKEN_MINUS
          && node->as.binary.op != MS_TOKEN_STAR)) {
    return false;
  }
  struct MsConstValue left;
  struct MsConstValue right;
  if (!msCompilerEvalConst(c, node->as.binary.left, depth + 1, &left)
      || !msCompilerEvalConst(c, node->as.binary.right, depth + 1, &right)) {
    return false;
  }
  if ((left.kind != MS_CONST_INT && left.kind != MS_CONST_FLOAT)
      || (right.kind != MS_CONST_INT && right.kind != MS_CONST_FLOAT)) {
    return false;
  }
  if (left.kind == MS_CONST_INT && right.kind == MS_CONST_INT) {
    bool overflow = node->as.binary.op == MS_TOKEN_PLUS
        ? msCompilerIntAddOverflows(left.intValue, right.intValue)
        : node->as.binary.op == MS_TOKEN_MINUS
            ? msCompilerIntSubOverflows(left.intValue, right.intValue)
            : msCompilerIntMulOverflows(left.intValue, right.intValue);
    if (overflow) {
      return false;
    }
    out->kind = MS_CONST_INT;
    out->intValue = node->as.binary.op == MS_TOKEN_PLUS ? left.intValue + right.intValue
        : node->as.binary.op == MS_TOKEN_MINUS ? left.intValue - right.intValue
                                               : left.intValue * right.intValue;
    return true;
  }
  double a = left.kind == MS_CONST_INT ? (double)left.intValue : left.floatValue;
  double b = right.kind == MS_CONST_INT ? (double)right.intValue : right.floatValue;
  out->kind = MS_CONST_FLOAT;
  out->floatValue = node->as.binary.op == MS_TOKEN_PLUS ? a + b
      : node->as.binary.op == MS_TOKEN_MINUS ? a - b : a * b;
  return true;
}

static void msCompilerEmitConst(struct MsCompiler* c, const struct MsConstValue* value) {
  switch (value->kind) {
    case MS_CONST_INT:
      msCompilerEmitConstObject(c, (struct MsObject*)msIntNew(c->heap, value->intValue));
      break;
    case MS_CONST_FLOAT:
      msCompilerEmitConstObject(c, (struct MsObject*)msFloatNew(c->heap, value->floatValue));
      break;
    case MS_CONST_BOOL:
      msCompilerEmitABC(c, value->boolValue ? MS_OP_LOAD_TRUE : MS_OP_LOAD_FALSE, 0, 0, 1);
      break;
    case MS_CONST_NIL:
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
      break;
    default:
      MS_UNREACHABLE();
  }
}

static void msCompilerCompileLogical(struct MsCompiler* c, const struct MsAst* node) {
  struct MsConstValue constant;
  if (msCompilerEvalConst(c, node->as.binary.left, 0, &constant)) {
    bool isAnd = node->as.binary.op == MS_TOKEN_KW_AND;
    bool truthy = msCompilerConstTruthy(&constant);
    if ((isAnd && !truthy) || (!isAnd && truthy)) {
      msCompilerEmitConst(c, &constant);
    } else {
      msCompilerCompileExpr(c, node->as.binary.right);
    }
    return;
  }
  if (c->sticky != MS_OK) {
    return;
  }
  int baseDepth = c->fn->stackDepth;
  int savedLocals = c->fn->scope.localCount;
  int slot = msCompilerAllocHiddenLocal(c);
  if (slot < 0) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  msCompilerCompileExpr(c, node->as.binary.left);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)slot, 0, 1);
  MsOpCode jumpOp = node->as.binary.op == MS_TOKEN_KW_AND ? MS_OP_JUMP_IF_FALSE : MS_OP_JUMP_IF_TRUE;
  int jump = msCompilerEmitJumpPlaceholder(c, jumpOp);
  if (c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  int branchDepth = c->fn->stackDepth;
  msCompilerCompileExpr(c, node->as.binary.right);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
  if (c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  msCompilerPatchToCurrent(c, jump, branchDepth);
  if (c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)slot, 0, 1);
  if (c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  c->fn->scope.localCount = savedLocals;
}

static void msCompilerCompileConditional(struct MsCompiler* c, const struct MsAst* node) {
  struct MsConstValue condition;
  if (msCompilerEvalConst(c, node->as.conditional.cond, 0, &condition)) {
    if (msCompilerConstTruthy(&condition)) {
      msCompilerCompileExpr(c, node->as.conditional.value);
    } else {
      msCompilerCompileExpr(c, node->as.conditional.elseValue);
    }
    return;
  }
  if (c->sticky != MS_OK) {
    return;
  }
  int baseDepth = c->fn->stackDepth;
  msCompilerCompileExpr(c, node->as.conditional.cond);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  msProtoSetLine(&c->fn->builder, node->line);
  int elseJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  int elseDepth = c->fn->stackDepth;
  msCompilerCompileExpr(c, node->as.conditional.value);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  msProtoSetLine(&c->fn->builder, node->line);
  int endJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  int endDepth = c->fn->stackDepth;
  c->fn->stackDepth = elseDepth;
  msCompilerPatchToCurrent(c, elseJump, elseDepth);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  msCompilerCompileExpr(c, node->as.conditional.elseValue);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
    return;
  }
  MS_ASSERT(c->fn->stackDepth == endDepth);
  msCompilerPatchToCurrent(c, endJump, endDepth);
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
  }
}

static MsOpCode msCompilerComparisonOpcode(MsCompareOp compare) {
  switch (compare) {
    case MS_CMP_LT: return MS_OP_LT;
    case MS_CMP_LE: return MS_OP_LE;
    case MS_CMP_GT: return MS_OP_GT;
    case MS_CMP_GE: return MS_OP_GE;
    case MS_CMP_EQ: return MS_OP_EQ;
    case MS_CMP_NE: return MS_OP_NE;
    case MS_CMP_IN:
    case MS_CMP_NOT_IN: return MS_OP_IN;
    case MS_CMP_IS:
    case MS_CMP_IS_NOT: return MS_OP_IS;
    default: return MS_OP_COUNT;
  }
}

static bool msCompilerComparisonIsNegated(MsCompareOp compare) {
  return compare == MS_CMP_NOT_IN || compare == MS_CMP_IS_NOT;
}

static void msCompilerPatchChainToCurrent(struct MsCompiler* c, int chainPc) {
  if (chainPc < 0 || c->sticky != MS_OK) {
    return;
  }
  int offset = msCompilerCurrentPc(c) - (chainPc + 1);
  if (offset < 0 || offset > UINT16_MAX) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_SYNTAX, 309, "comparison chain size limit exceeded");
    return;
  }
  uint32_t* instruction = &c->fn->builder.proto.code[chainPc];
  MS_ASSERT(msOpDecodeOp(*instruction) == MS_OP_CMP_CHAIN);
  *instruction = msOpEncodeABC(MS_OP_CMP_CHAIN, msOpDecodeA(*instruction), (uint16_t)offset);
}

static void msCompilerCompileDirectChain(struct MsCompiler* c, const struct MsAst* node) {
  size_t count = node->as.compareChain.opCount;
  struct MsJumpPatchList chains = { .pcs = NULL, .count = 0, .cap = 0 };
  msCompilerCompileExpr(c, node->as.compareChain.operands.items[0]);
  msCompilerCompileExpr(c, node->as.compareChain.operands.items[1]);
  for (size_t i = 0; i + 1 < count && c->sticky == MS_OK; ++i) {
    msProtoSetLine(&c->fn->builder, node->line);
    int chain = msCompilerEmitABC(c, MS_OP_CMP_CHAIN,
        (uint8_t)msCompilerComparisonOpcode(node->as.compareChain.ops[i]), 0, -1);
    if (!msCompilerPatchListAppend(c, &chains, chain)) {
      break;
    }
    msCompilerCompileExpr(c, node->as.compareChain.operands.items[i + 2]);
  }
  if (c->sticky == MS_OK) {
    msProtoSetLine(&c->fn->builder, node->line);
    msCompilerEmitABC(c, msCompilerComparisonOpcode(node->as.compareChain.ops[count - 1]), 0, 0, -1);
  }
  for (int i = 0; i < chains.count; ++i) {
    msCompilerPatchChainToCurrent(c, chains.pcs[i]);
  }
  msCompilerPatchListDestroy(&chains);
}

static void msCompilerCompileGenericChain(struct MsCompiler* c, const struct MsAst* node) {
  size_t count = node->as.compareChain.opCount;
  int baseDepth = c->fn->stackDepth;
  int savedLocals = c->fn->scope.localCount;
  int slot = msCompilerAllocHiddenLocal(c);
  struct MsJumpPatchList failures = {
    .pcs = NULL,
    .count = 0,
    .cap = 0,
  };
  if (slot < 0) {
    return;
  }
  for (size_t i = 0; i < count && c->sticky == MS_OK; ++i) {
    if (i == 0) {
      msCompilerCompileExpr(c, node->as.compareChain.operands.items[0]);
    } else {
      msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)slot, 0, 1);
    }
    msCompilerCompileExpr(c, node->as.compareChain.operands.items[i + 1]);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)slot, 0, 1);
    msCompilerEmitABC(c, msCompilerComparisonOpcode(node->as.compareChain.ops[i]), 0, 0, -1);
    if (msCompilerComparisonIsNegated(node->as.compareChain.ops[i])) {
      msCompilerEmitABC(c, MS_OP_NOT, 0, 0, 0);
    }
    msProtoSetLine(&c->fn->builder, node->line);
    int failure = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
    if (!msCompilerPatchListAppend(c, &failures, failure)) {
      break;
    }
  }
  if (c->sticky == MS_OK) {
    msCompilerEmitABC(c, MS_OP_LOAD_TRUE, 0, 0, 1);
  }
  msProtoSetLine(&c->fn->builder, node->line);
  int endJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
  c->fn->stackDepth = baseDepth;
  for (int i = 0; i < failures.count; ++i) {
    msCompilerPatchToCurrent(c, failures.pcs[i], baseDepth);
  }
  if (c->sticky == MS_OK) {
    msCompilerEmitABC(c, MS_OP_LOAD_FALSE, 0, 0, 1);
  }
  msCompilerPatchToCurrent(c, endJump, baseDepth + 1);
  msCompilerPatchListDestroy(&failures);
  c->fn->scope.localCount = savedLocals;
  if (c->sticky != MS_OK) {
    c->fn->stackDepth = baseDepth;
  }
}

static void msCompilerCompileComparison(struct MsCompiler* c, const struct MsAst* node) {
  size_t count = node->as.compareChain.opCount;
  if (count == 0 || node->as.compareChain.operands.count != count + 1) {
    msCompilerReport(c, node, 307, "invalid comparison chain");
    return;
  }
  if (count > 1) {
    bool hasNegated = false;
    for (size_t i = 0; i < count; ++i) {
      if (msCompilerComparisonOpcode(node->as.compareChain.ops[i]) == MS_OP_COUNT) {
        msCompilerFail(c, node, MS_ERROR_SYNTAX, 307, "comparison operator is not implemented");
        return;
      }
      if (msCompilerComparisonIsNegated(node->as.compareChain.ops[i])) {
        hasNegated = true;
      }
    }
    if (hasNegated) {
      msCompilerCompileGenericChain(c, node);
    } else {
      msCompilerCompileDirectChain(c, node);
    }
    return;
  }
  msCompilerCompileExpr(c, node->as.compareChain.operands.items[0]);
  msCompilerCompileExpr(c, node->as.compareChain.operands.items[1]);
  MsCompareOp compare = node->as.compareChain.ops[0];
  MsOpCode op = msCompilerComparisonOpcode(compare);
  if (op == MS_OP_COUNT) {
    msCompilerReport(c, node, 307, "comparison operator is not implemented");
    return;
  }
  msCompilerEmitABC(c, op, 0, 0, -1);
  if (msCompilerComparisonIsNegated(compare)) {
    msCompilerEmitABC(c, MS_OP_NOT, 0, 0, 0);
  }
}

static void msCompilerReportDuplicateKeyword(struct MsCompiler* c, const struct MsAst* node) {
  const char* name = node->as.kwArg.start;
  size_t nameLen = node->as.kwArg.length;
  bool reported = nameLen > INT_MAX
      ? msDiagReport(c->diags, node->line, node->column, 307, "duplicate keyword argument")
      : msDiagReport(c->diags, node->line, node->column, 307,
          "duplicate keyword argument '%.*s'", (int)nameLen, name);
  if ((!reported || msDiagListIsFull(c->diags)) && c->sticky == MS_OK) {
    c->sticky = MS_ERROR_SYNTAX;
  }
}

static struct MsObject* msCompilerMakeKeywordNames(struct MsCompiler* c, const struct MsAst* node,
    size_t keywordCount) {
  struct MsList* list = (struct MsList*)msObjectAlloc(c->heap, MS_TYPE_LIST, sizeof(struct MsList));
  if (list == NULL) {
    msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
    return NULL;
  }
  list->items = NULL;
  list->len = 0;
  list->capacity = 0;
  if (keywordCount > 0) {
    list->items = msAlloc(keywordCount * sizeof(*list->items));
    if (list->items == NULL) {
      msObjectFree(c->heap, (struct MsObject*)list);
      msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
      return NULL;
    }
    list->capacity = (int64_t)keywordCount;
  }
  for (size_t i = 0; i < node->as.call.args.count; ++i) {
    const struct MsAst* arg = node->as.call.args.items[i];
    if (arg->kind != MS_AST_KW_ARG) {
      continue;
    }
    struct MsString* name = msStringNew(c->heap, arg->as.kwArg.start, arg->as.kwArg.length);
    if (name == NULL) {
      msObjectFree(c->heap, (struct MsObject*)list);
      msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
      return NULL;
    }
    list->items[list->len++] = (struct MsObject*)name;
  }
  return (struct MsObject*)list;
}

static bool msCompilerIsSuper(const struct MsAst* node) {
  return node != NULL && node->kind == MS_AST_IDENT && node->as.literal.length == 5
      && memcmp(node->as.literal.start, "super", 5) == 0;
}

static void msCompilerCompileCall(struct MsCompiler* c, const struct MsAst* node, bool tail) {
  size_t count = node->as.call.args.count;
  size_t positionalCount = 0;
  size_t keywordCount = 0;
  for (size_t i = 0; i < count; ++i) {
    if (node->as.call.args.items[i]->kind == MS_AST_KW_ARG) {
      ++keywordCount;
    } else {
      ++positionalCount;
    }
  }
  if (positionalCount > 255) {
    msCompilerReport(c, node, 312, "more than 255 positional arguments");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  if (keywordCount > 65535) {
    msCompilerReport(c, node, 312, "more than 65535 keyword arguments");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    const struct MsAst* arg = node->as.call.args.items[i];
    if (arg->kind != MS_AST_KW_ARG) {
      continue;
    }
    for (size_t j = 0; j < i; ++j) {
      const struct MsAst* previous = node->as.call.args.items[j];
      if (previous->kind == MS_AST_KW_ARG
          && previous->as.kwArg.length == arg->as.kwArg.length
          && memcmp(previous->as.kwArg.start, arg->as.kwArg.start, arg->as.kwArg.length) == 0) {
        msCompilerReportDuplicateKeyword(c, arg);
        msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
        return;
      }
    }
  }
  bool superCall = node->as.call.callee->kind == MS_AST_ATTR
      && msCompilerIsSuper(node->as.call.callee->as.attr.target);
  if (superCall && (!c->fn->isInstanceMethod || keywordCount != 0)) {
    msCompilerReport(c, node, 307, "super requires a positional method call inside an instance method");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  bool methodCall = node->as.call.callee->kind == MS_AST_ATTR
      && (superCall || (keywordCount == 0 && !tail));
  if (methodCall) {
    const struct MsAst* attr = node->as.call.callee;
    if (superCall) {
      msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, 0, 0, 1);
    } else {
      msCompilerCompileExpr(c, attr->as.attr.target);
    }
    int nameIndex = msCompilerAttrNameIndex(c, attr);
    if (nameIndex >= 0 && c->sticky == MS_OK) {
      msCompilerEmitABC(c, superCall ? MS_OP_LOAD_SUPER : MS_OP_LOAD_METHOD,
          0, (uint16_t)nameIndex, 1);
    }
  } else {
    msCompilerCompileExpr(c, node->as.call.callee);
  }
  if (c->sticky != MS_OK) {
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    const struct MsAst* arg = node->as.call.args.items[i];
    msCompilerCompileExpr(c, arg->kind == MS_AST_KW_ARG ? arg->as.kwArg.value : arg);
    if (c->sticky != MS_OK) {
      return;
    }
  }
  MsOpCode callOp = tail ? MS_OP_TAIL_CALL : MS_OP_CALL;
  if (keywordCount == 0) {
    if (methodCall) {
      msCompilerEmitABC(c, MS_OP_CALL_METHOD, (uint8_t)positionalCount, 0,
          -(int)positionalCount - 1);
    } else {
      msCompilerEmitABC(c, callOp, (uint8_t)positionalCount, 0, -(int)positionalCount);
    }
    return;
  }
  struct MsObject* names = msCompilerMakeKeywordNames(c, node, keywordCount);
  if (names == NULL) {
    return;
  }
  int namesIndex = msProtoAddConst(&c->fn->builder, names);
  if (namesIndex < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  int encodedNamesIndex = namesIndex;
  callOp = tail ? MS_OP_TAIL_CALL : MS_OP_CALL_KW;
  if (tail) {
    // TAIL_CALL reserves Bx == 0 for positional calls and stores keyword table index + 1.
    if (namesIndex == UINT16_MAX) {
      msCompilerReport(c, node, 309, "proto size limit exceeded for tail keyword call");
      return;
    }
    ++encodedNamesIndex;
  }
  msCompilerEmitABC(c, callOp, (uint8_t)positionalCount, (uint16_t)encodedNamesIndex, -(int)count);
}

static MsOpCode msCompilerBinaryOp(MsTokenType token) {
  switch (token) {
    case MS_TOKEN_PLUS:
    case MS_TOKEN_PLUS_EQUAL: return MS_OP_ADD;
    case MS_TOKEN_MINUS:
    case MS_TOKEN_MINUS_EQUAL: return MS_OP_SUB;
    case MS_TOKEN_STAR:
    case MS_TOKEN_STAR_EQUAL: return MS_OP_MUL;
    case MS_TOKEN_SLASH:
    case MS_TOKEN_SLASH_EQUAL: return MS_OP_DIV;
    case MS_TOKEN_KW_DIV: return MS_OP_FLOORDIV;
    case MS_TOKEN_PERCENT:
    case MS_TOKEN_PERCENT_EQUAL: return MS_OP_MOD;
    case MS_TOKEN_DOUBLE_STAR:
    case MS_TOKEN_DOUBLE_STAR_EQUAL: return MS_OP_POW;
    case MS_TOKEN_SHIFT_LEFT:
    case MS_TOKEN_SHIFT_LEFT_EQUAL: return MS_OP_SHL;
    case MS_TOKEN_SHIFT_RIGHT:
    case MS_TOKEN_SHIFT_RIGHT_EQUAL: return MS_OP_SHR;
    case MS_TOKEN_AMP:
    case MS_TOKEN_AMP_EQUAL: return MS_OP_BITAND;
    case MS_TOKEN_PIPE:
    case MS_TOKEN_PIPE_EQUAL: return MS_OP_BITOR;
    case MS_TOKEN_CARET:
    case MS_TOKEN_CARET_EQUAL: return MS_OP_BITXOR;
    default: return MS_OP_COUNT;
  }
}

static void msCompilerCompileBinary(struct MsCompiler* c, const struct MsAst* node) {
  MsOpCode op = msCompilerBinaryOp(node->as.binary.op);
  if (op == MS_OP_COUNT) {
    msCompilerReport(c, node, 307, "binary operator is not implemented in task 07");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  msCompilerCompileExpr(c, node->as.binary.left);
  msCompilerCompileExpr(c, node->as.binary.right);
  msCompilerEmitABC(c, op, 0, 0, -1);
}

static void msCompilerCompileUnary(struct MsCompiler* c, const struct MsAst* node) {
  if (node->as.unary.op == MS_TOKEN_PLUS) {
    msCompilerCompileExpr(c, node->as.unary.operand);
    msCompilerEmitABC(c, MS_OP_ADD, 1, 0, 0);
    return;
  }
  msCompilerCompileExpr(c, node->as.unary.operand);
  switch (node->as.unary.op) {
    case MS_TOKEN_MINUS:
      msCompilerEmitABC(c, MS_OP_NEG, 0, 0, 0);
      break;
    case MS_TOKEN_TILDE:
      msCompilerEmitABC(c, MS_OP_INVERT, 0, 0, 0);
      break;
    case MS_TOKEN_KW_NOT:
      msCompilerEmitABC(c, MS_OP_NOT, 0, 0, 0);
      break;
    default:
      msCompilerReport(c, node, 307, "unary operator is not implemented in task 07");
      break;
  }
}

typedef enum {
  MS_RESOLVE_LOCAL,
  MS_RESOLVE_UPVALUE,
  MS_RESOLVE_GLOBAL
} MsResolveKind;

static struct MsString* msCompilerNameFromSlice(struct MsCompiler* c, const char* start, size_t len) {
  struct MsString* name = msStringNew(c->heap, start, len);
  if (name == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
  }
  return name;
}

static bool msCompilerHasPendingGlobalDecl(const struct MsFuncCtx* fn, const struct MsString* name) {
  for (struct MsGlobalDecl* decl = fn->pendingGlobalDecls; decl != NULL; decl = decl->next) {
    if (msStringEquals(decl->name, name)) {
      return true;
    }
  }
  return false;
}

static void msCompilerAddPendingGlobalDecl(struct MsCompiler* c, struct MsString* name) {
  if (msCompilerHasPendingGlobalDecl(c->fn, name)) {
    return;
  }
  struct MsGlobalDecl* decl = msAlloc(sizeof(*decl));
  if (decl == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
    return;
  }
  decl->name = name;
  decl->next = c->fn->pendingGlobalDecls;
  c->fn->pendingGlobalDecls = decl;
}

static bool msCompilerConsumePendingGlobalDecl(struct MsFuncCtx* fn, const struct MsString* name) {
  struct MsGlobalDecl** link = &fn->pendingGlobalDecls;
  while (*link != NULL) {
    struct MsGlobalDecl* decl = *link;
    if (msStringEquals(decl->name, name)) {
      *link = decl->next;
      msFree(decl);
      return true;
    }
    link = &decl->next;
  }
  return false;
}

static void msCompilerFreePendingGlobalDecls(struct MsFuncCtx* fn) {
  while (fn->pendingGlobalDecls != NULL) {
    struct MsGlobalDecl* decl = fn->pendingGlobalDecls;
    fn->pendingGlobalDecls = decl->next;
    msFree(decl);
  }
}

static int msCompilerResolveLocalInFunc(const struct MsFuncCtx* fn, const struct MsString* name) {
  return msScopeResolveLocal(&fn->scope, name);
}

static int msCompilerAddUpvalue(struct MsCompiler* c, struct MsFuncCtx* fn,
    uint8_t inStack, uint16_t index) {
  for (int i = 0; i < fn->upvalueCount; ++i) {
    if (fn->upvalues[i].inStack == inStack && fn->upvalues[i].index == index) {
      return i;
    }
  }
  if (fn->upvalueCount >= MS_SCOPE_MAX_LOCALS) {
    msCompilerFail(c, fn->currentNode, MS_ERROR_SYNTAX, 306, "too many upvalues");
    return -1;
  }
  int slot = fn->upvalueCount++;
  fn->upvalues[slot].inStack = inStack;
  fn->upvalues[slot].index = index;
  return slot;
}

static int msCompilerResolveUpvalue(struct MsCompiler* c, struct MsFuncCtx* fn,
    const struct MsString* name) {
  struct MsFuncCtx* parent = fn->parent;
  if (parent == NULL) {
    return -1;
  }
  int parentSlot = msCompilerResolveLocalInFunc(parent, name);
  if (parentSlot >= 0) {
    parent->scope.locals[parentSlot].isCaptured = true;
    return msCompilerAddUpvalue(c, fn, 1, (uint16_t)parentSlot);
  }
  int parentUpvalue = msCompilerResolveUpvalue(c, parent, name);
  if (parentUpvalue < 0) {
    return -1;
  }
  return msCompilerAddUpvalue(c, fn, 0, (uint16_t)parentUpvalue);
}

static MsResolveKind msCompilerResolveName(struct MsCompiler* c, const struct MsString* name, int* slot) {
  *slot = msCompilerResolveLocalInFunc(c->fn, name);
  if (*slot >= 0) {
    return MS_RESOLVE_LOCAL;
  }
  if (msScopeIsMarkedGlobal(&c->fn->scope, name)) {
    return MS_RESOLVE_GLOBAL;
  }
  *slot = msCompilerResolveUpvalue(c, c->fn, name);
  if (*slot >= 0 || c->sticky != MS_OK) {
    return MS_RESOLVE_UPVALUE;
  }
  return MS_RESOLVE_GLOBAL;
}

static bool msCompilerValidateStore(struct MsCompiler* c, struct MsString* name,
    const struct MsAst* target) {
  int slot = -1;
  MsResolveKind kind = msCompilerResolveName(c, name, &slot);
  if (kind != MS_RESOLVE_GLOBAL || msScopeIsMarkedGlobal(&c->fn->scope, name)) {
    return true;
  }
  if (c->state != NULL && msStateGetGlobal(c->state, name) != NULL) {
    return true;
  }
  if (c->sticky == MS_OK) {
    uint32_t line = target != NULL ? target->line : 0;
    uint32_t column = target != NULL ? target->column : 0;
    msDiagReport(c->diags, line, column, 301, "assignment to undeclared name '%s'",
        msStringData(name));
    c->sticky = MS_ERROR_SYNTAX;
  }
  return false;
}

static int msCompilerDeclareLocal(struct MsCompiler* c, struct MsString* name) {
  struct MsFuncCtx* fn = c->fn;
  if (fn->scope.localCount >= MS_SCOPE_MAX_LOCALS) {
    msCompilerFail(c, fn->currentNode, MS_ERROR_SYNTAX, 306, "too many local slots");
    return -1;
  }
  return msScopeDeclareLocal(&fn->scope, name);
}

static void msCompilerPushScope(struct MsCompiler* c) {
  struct MsFuncCtx* fn = c->fn;
  if (fn->scope.scopeDepth + 1 >= MS_SCOPE_MAX_DEPTH) {
    msCompilerFail(c, fn->currentNode, MS_ERROR_SYNTAX, 306, "block nesting depth exceeded");
    return;
  }
  msScopeBeginBlock(&fn->scope);
}

static void msCompilerPopScope(struct MsCompiler* c) {
  int capturedBase = msScopeCapturedBaseAtDepth(&c->fn->scope, c->fn->scope.scopeDepth);
  if (capturedBase >= 0) {
    msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)capturedBase, 0, 0);
  }
  msScopeEndBlock(&c->fn->scope);
}

static void msCompilerEmitLoadName(struct MsCompiler* c, struct MsString* name) {
  int slot = -1;
  MsResolveKind kind = msCompilerResolveName(c, name, &slot);
  if (kind == MS_RESOLVE_LOCAL) {
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)slot, 0, 1);
    return;
  }
  if (kind == MS_RESOLVE_UPVALUE) {
    msCompilerEmitABC(c, MS_OP_LOAD_UPVAL, (uint8_t)slot, 0, 1);
    return;
  }
  int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)name);
  if (index < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_LOAD_GLOBAL, 0, (uint16_t)index, 1);
}

static void msCompilerEmitStoreName(struct MsCompiler* c, struct MsString* name) {
  int slot = -1;
  MsResolveKind kind = msCompilerResolveName(c, name, &slot);
  if (kind == MS_RESOLVE_LOCAL) {
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
    return;
  }
  if (kind == MS_RESOLVE_UPVALUE) {
    msCompilerEmitABC(c, MS_OP_STORE_UPVAL, (uint8_t)slot, 0, -1);
    return;
  }
  int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)name);
  if (index < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_STORE_GLOBAL, 0, (uint16_t)index, -1);
}

static int msCompilerAttrNameIndex(struct MsCompiler* c, const struct MsAst* node) {
  struct MsString* name = msCompilerNameFromSlice(c, node->as.attr.start, node->as.attr.length);
  if (name == NULL) {
    return -1;
  }
  int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)name);
  if (index < 0) {
    msCompilerSyncBuilder(c);
  }
  return index;
}

static const struct MsAst* msCompilerTargetIdent(const struct MsAst* target) {
  if (target->kind == MS_AST_UNARY && target->as.unary.op == MS_TOKEN_STAR) {
    target = target->as.unary.operand;
  }
  return target->kind == MS_AST_IDENT ? target : NULL;
}

static int msCompilerStarTarget(const struct MsAstList* targets) {
  for (size_t i = 0; i < targets->count; ++i) {
    const struct MsAst* target = targets->items[i];
    if (target->kind == MS_AST_UNARY && target->as.unary.op == MS_TOKEN_STAR) {
      return (int)i;
    }
  }
  return -1;
}

static void msCompilerCompileSliceParts(struct MsCompiler* c, const struct MsAst* node);

static void msCompilerCompileDeclOrAssign(struct MsCompiler* c, const struct MsAst* node) {
  const struct MsAstList* targets = &node->as.decl.targets;
  const struct MsAstList* values = &node->as.decl.values;
  if (node->kind == MS_AST_ASSIGN && targets->count == 1 && targets->items[0]->kind == MS_AST_ATTR) {
    const struct MsAst* target = targets->items[0];
    if (values->count != 1) {
      msCompilerReport(c, node, 307, "attribute assignment requires one value");
      return;
    }
    msCompilerCompileExpr(c, target->as.attr.target);
    msCompilerCompileExpr(c, values->items[0]);
    int index = msCompilerAttrNameIndex(c, target);
    if (index >= 0 && c->sticky == MS_OK) {
      msCompilerEmitABC(c, MS_OP_SET_ATTR, 0, (uint16_t)index, -2);
    }
    return;
  }
  if (node->kind == MS_AST_ASSIGN && targets->count == 1 && targets->items[0]->kind == MS_AST_INDEX) {
    const struct MsAst* target = targets->items[0];
    if (values->count != 1) {
      msCompilerReport(c, node, 307, "indexed assignment requires one value");
      return;
    }
    msCompilerCompileExpr(c, target->as.index.target);
    msCompilerCompileExpr(c, target->as.index.index);
    msCompilerCompileExpr(c, values->items[0]);
    msCompilerEmitABC(c, MS_OP_SET_INDEX, 0, 0, -3);
    return;
  }
  if (node->kind == MS_AST_ASSIGN && targets->count == 1 && targets->items[0]->kind == MS_AST_SLICE) {
    const struct MsAst* target = targets->items[0];
    if (values->count != 1) {
      msCompilerReport(c, node, 307, "slice assignment requires one value");
      return;
    }
    msCompilerCompileExpr(c, values->items[0]);
    msCompilerCompileSliceParts(c, target);
    msCompilerEmitABC(c, MS_OP_SET_SLICE, 0, 0, -5);
    return;
  }
  int starIndex = msCompilerStarTarget(targets);
  if (starIndex >= 0 && targets->count < 2) {
    msCompilerReport(c, node, 307, "lone-star requires at least two unpack targets");
    return;
  }
  for (size_t i = 0; i < targets->count; ++i) {
    if (msCompilerTargetIdent(targets->items[i]) == NULL) {
      msCompilerReport(c, targets->items[i], 301,
          "unsupported assignment target (attribute and indexing require one target)");
      return;
    }
  }
  if (values->count > 1
      && ((starIndex < 0 && values->count != targets->count)
          || (starIndex >= 0 && values->count + 1 < targets->count))) {
    msDiagReport(c->diags, node->line, node->column, 303, "cannot assign %zu values to %zu targets",
        values->count, targets->count);
    c->sticky = MS_ERROR_SYNTAX;
    return;
  }
  if (values->count == 1 && targets->count > 1) {
    if (targets->count > 255) {
      msCompilerFail(c, node, MS_ERROR_SYNTAX, 306, "too many assignment targets");
      return;
    }
    msCompilerCompileExpr(c, values->items[0]);
    msCompilerEmitABC(c, MS_OP_UNPACK, (uint8_t)targets->count,
        starIndex < 0 ? MS_UNPACK_NO_STAR : (uint16_t)starIndex, (int)targets->count - 1);
    if (c->sticky == MS_OK && c->fn->stackMax < c->fn->stackDepth + 1) {
      c->fn->stackMax = c->fn->stackDepth + 1;
    }
  } else if (starIndex >= 0) {
    size_t middleCount = values->count - targets->count + 1;
    if (middleCount > 255) {
      msCompilerReport(c, node, 312, "more than 255 container items");
      return;
    }
    for (int i = 0; i < starIndex; ++i) {
      msCompilerCompileExpr(c, values->items[i]);
    }
    for (size_t i = 0; i < middleCount; ++i) {
      msCompilerCompileExpr(c, values->items[starIndex + i]);
    }
    msCompilerEmitABC(c, MS_OP_BUILD_LIST, (uint8_t)middleCount, 0, 1 - (int)middleCount);
    for (size_t i = starIndex + middleCount; i < values->count; ++i) {
      msCompilerCompileExpr(c, values->items[i]);
    }
  } else {
    for (size_t i = 0; i < values->count; ++i) {
      msCompilerCompileExpr(c, values->items[i]);
    }
  }
  if (c->sticky != MS_OK) {
    return;
  }
  bool declaredAny = false;
  if (node->kind == MS_AST_DECL) {
    for (size_t i = 0; i < targets->count; ++i) {
      const struct MsAst* target = msCompilerTargetIdent(targets->items[i]);
      struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
      if (name == NULL) {
        return;
      }
      if (c->fn->isModule && c->fn->scope.scopeDepth == 0) {
        if (!msScopeIsMarkedGlobal(&c->fn->scope, name)) {
          MsResult result = msScopeMarkGlobal(&c->fn->scope, name);
          if (result != MS_OK) {
            msCompilerFail(c, node, result, 0, "out of memory");
            return;
          }
          declaredAny = true;
        } else if (msCompilerConsumePendingGlobalDecl(c->fn, name)) {
          declaredAny = true;
        }
        continue;
      }
      if (!c->fn->isModule && msScopeIsMarkedGlobal(&c->fn->scope, name)) {
        msCompilerFailName(c, node, MS_ERROR_SYNTAX, 304,
            "name '%s' is global before local declaration", name);
        return;
      }
      if (!msScopeHasLocalAtDepth(&c->fn->scope, name)) {
        int slot = msCompilerDeclareLocal(c, name);
        if (slot < 0) {
          return;
        }
        declaredAny = true;
      }
    }
  }
  for (size_t i = targets->count; i > 0; --i) {
    const struct MsAst* target = msCompilerTargetIdent(targets->items[i - 1]);
    struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
    if (name == NULL) {
      return;
    }
    if (node->kind == MS_AST_ASSIGN && !msCompilerValidateStore(c, name, target)) {
      return;
    }
    msCompilerEmitStoreName(c, name);
    if (c->sticky != MS_OK) {
      return;
    }
  }
  if (node->kind == MS_AST_DECL && !declaredAny) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 302, "no new variables on left side of :=");
  }
}

static void msCompilerCompileAugAssign(struct MsCompiler* c, const struct MsAst* node) {
  const struct MsAst* target = node->as.augAssign.target;
  if (target != NULL && target->kind == MS_AST_ATTR) {
    MsOpCode attrOp = msCompilerBinaryOp(node->as.augAssign.op);
    if (attrOp == MS_OP_COUNT) {
      msCompilerReport(c, node, 307, "augmented assignment operator is not implemented");
      return;
    }
    int objectSlot = msCompilerAllocHiddenLocal(c);
    int valueSlot = msCompilerAllocHiddenLocal(c);
    if (objectSlot < 0 || valueSlot < 0) {
      return;
    }
    msCompilerCompileExpr(c, target->as.attr.target);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)objectSlot, 0, -1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)objectSlot, 0, 1);
    int index = msCompilerAttrNameIndex(c, target);
    if (index < 0) {
      return;
    }
    msCompilerEmitABC(c, MS_OP_GET_ATTR, 0, (uint16_t)index, 0);
    msCompilerCompileExpr(c, node->as.augAssign.value);
    msCompilerEmitABC(c, attrOp, 0, 0, -1);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)valueSlot, 0, -1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)objectSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)valueSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_SET_ATTR, 0, (uint16_t)index, -2);
    return;
  }
  if (target != NULL && target->kind == MS_AST_INDEX) {
    MsOpCode indexOp = msCompilerBinaryOp(node->as.augAssign.op);
    if (indexOp == MS_OP_COUNT) {
      msCompilerReport(c, node, 307, "augmented assignment operator is not implemented");
      return;
    }
    int savedLocals = c->fn->scope.localCount;
    int targetSlot = msCompilerAllocHiddenLocal(c);
    int indexSlot = msCompilerAllocHiddenLocal(c);
    int valueSlot = msCompilerAllocHiddenLocal(c);
    if (targetSlot < 0 || indexSlot < 0 || valueSlot < 0) {
      c->fn->scope.localCount = savedLocals;
      return;
    }
    msCompilerCompileExpr(c, target->as.index.target);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)targetSlot, 0, -1);
    msCompilerCompileExpr(c, target->as.index.index);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)indexSlot, 0, -1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)targetSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)indexSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_INDEX, 0, 0, -1);
    msCompilerCompileExpr(c, node->as.augAssign.value);
    msCompilerEmitABC(c, indexOp, 0, 0, -1);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)valueSlot, 0, -1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)targetSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)indexSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)valueSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_SET_INDEX, 0, 0, -3);
    c->fn->scope.localCount = savedLocals;
    return;
  }
  if (target == NULL || target->kind != MS_AST_IDENT) {
    msCompilerReport(c, node, 307, "unsupported augmented assignment target");
    return;
  }
  MsOpCode op = msCompilerBinaryOp(node->as.augAssign.op);
  if (op == MS_OP_COUNT) {
    msCompilerReport(c, node, 307, "augmented assignment operator is not implemented");
    return;
  }
  struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
  if (name == NULL || !msCompilerValidateStore(c, name, target)) {
    return;
  }
  msCompilerEmitLoadName(c, name);
  msCompilerCompileExpr(c, node->as.augAssign.value);
  msCompilerEmitABC(c, op, 0, 0, -1);
  msCompilerEmitStoreName(c, name);
}

static void msCompilerCompileIncDec(struct MsCompiler* c, const struct MsAst* node) {
  const struct MsAst* target = node->as.augAssign.target;
  if (target == NULL || target->kind != MS_AST_IDENT) {
    msCompilerReport(c, node, 307, "indexed/attribute inc/dec is not implemented");
    return;
  }
  struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
  if (name == NULL || !msCompilerValidateStore(c, name, target)) {
    return;
  }
  msCompilerEmitLoadName(c, name);
  msCompilerEmitConstObject(c, (struct MsObject*)msIntNew(c->heap, 1));
  MsOpCode op = node->as.augAssign.op == MS_TOKEN_PLUS_PLUS ? MS_OP_ADD : MS_OP_SUB;
  MS_ASSERT(node->as.augAssign.op == MS_TOKEN_PLUS_PLUS || node->as.augAssign.op == MS_TOKEN_MINUS_MINUS);
  msCompilerEmitABC(c, op, 0, 0, -1);
  msCompilerEmitStoreName(c, name);
}

static void msCompilerCompileComprehensionLevel(struct MsCompiler* c, const struct MsAst* node,
    size_t clauseIndex, int levelCount) {
  const struct MsAstList* clauses = &node->as.comprehension.clauses;
  const struct MsAst* forNode = clauses->items[clauseIndex];
  if (levelCount >= 255) {
    msCompilerReport(c, forNode, 306, "comprehension nesting depth exceeded");
    return;
  }
  const struct MsAstList* targets = &forNode->as.forStmt.targets;
  int baseDepth = c->fn->stackDepth - 1;
  int targetBase = c->fn->scope.localCount;
  if (targets->count == 0 || targets->count > 255) {
    msCompilerReport(c, forNode, 306, "invalid comprehension target count");
    return;
  }
  for (size_t i = 0; i < targets->count; ++i) {
    const struct MsAst* target = msCompilerTargetIdent(targets->items[i]);
    if (target == NULL) {
      msCompilerReport(c, targets->items[i], 301, "comprehension target must be an identifier");
      return;
    }
    struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
    if (name == NULL || msCompilerDeclareLocal(c, name) < 0) {
      return;
    }
  }

  int loopDepth = baseDepth + 1;
  int loopHead = msCompilerCurrentPc(c);
  msProtoSetLine(&c->fn->builder, forNode->line);
  int exhaustedJump = msCompilerEmitJumpPlaceholder(c, MS_OP_ITER_NEXT);
  int starIndex = msCompilerStarTarget(targets);
  if (targets->count == 1 && starIndex < 0) {
    const struct MsAst* target = msCompilerTargetIdent(targets->items[0]);
    struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
    if (name != NULL) {
      msCompilerEmitStoreName(c, name);
    }
  } else {
    msCompilerEmitABC(c, MS_OP_UNPACK, (uint8_t)targets->count,
        starIndex < 0 ? MS_UNPACK_NO_STAR : (uint16_t)starIndex, (int)targets->count - 1);
    if (c->sticky == MS_OK && c->fn->stackMax < c->fn->stackDepth + 1) {
      c->fn->stackMax = c->fn->stackDepth + 1;
    }
    for (size_t i = targets->count; i > 0; --i) {
      const struct MsAst* target = msCompilerTargetIdent(targets->items[i - 1]);
      struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start,
          target->as.literal.length);
      if (name != NULL) {
        msCompilerEmitStoreName(c, name);
      }
    }
  }

  struct MsJumpPatchList filters = {0};
  size_t nextIndex = clauseIndex + 1;
  while (nextIndex < clauses->count && clauses->items[nextIndex]->kind == MS_AST_IF) {
    const struct MsAst* filter = clauses->items[nextIndex++];
    msCompilerCompileExpr(c, filter->as.ifStmt.cond);
    msProtoSetLine(&c->fn->builder, filter->line);
    int skip = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
    (void)msCompilerPatchListAppend(c, &filters, skip);
  }

  if (nextIndex < clauses->count) {
    const struct MsAst* nextFor = clauses->items[nextIndex];
    if (nextFor->kind != MS_AST_FOR) {
      msCompilerReport(c, nextFor, 307, "invalid comprehension clause");
    } else {
      msCompilerCompileExpr(c, nextFor->as.forStmt.iterable);
      msCompilerEmitABC(c, MS_OP_GET_ITER, 0, 0, 0);
      msCompilerCompileComprehensionLevel(c, node, nextIndex, levelCount + 1);
    }
  } else if (node->kind == MS_AST_DICT_COMP) {
    msCompilerCompileExpr(c, node->as.comprehension.key);
    msCompilerCompileExpr(c, node->as.comprehension.elem);
    msCompilerEmitABC(c, MS_OP_DICT_ADD, (uint8_t)(levelCount + 1), 0, -2);
  } else {
    msCompilerCompileExpr(c, node->as.comprehension.elem);
    MsOpCode addOp = node->kind == MS_AST_LIST_COMP ? MS_OP_APPEND : MS_OP_SET_ADD;
    msCompilerEmitABC(c, addOp, (uint8_t)(levelCount + 1), 0, -1);
  }

  for (int i = 0; i < filters.count; ++i) {
    msCompilerPatchToCurrent(c, filters.pcs[i], loopDepth);
  }
  int capturedBase = msScopeCapturedBaseFrom(&c->fn->scope, targetBase);
  if (capturedBase >= 0) {
    msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)capturedBase, 0, 0);
  }
  msProtoSetLine(&c->fn->builder, forNode->line);
  msCompilerEmitBackEdge(c, loopHead);
  c->fn->stackDepth = baseDepth;
  msCompilerPatchToCurrent(c, exhaustedJump, baseDepth);
  msCompilerPatchListDestroy(&filters);
}

static void msCompilerCompileComprehension(struct MsCompiler* c, const struct MsAst* node) {
  const struct MsAstList* clauses = &node->as.comprehension.clauses;
  if (clauses->count == 0 || clauses->items[0]->kind != MS_AST_FOR) {
    msCompilerReport(c, node, 307, "comprehension requires a for clause");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  const struct MsAst* firstFor = clauses->items[0];
  int baseDepth = c->fn->stackDepth;
  int savedLocals = c->fn->scope.localCount;
  msCompilerCompileExpr(c, firstFor->as.forStmt.iterable);
  msCompilerEmitABC(c, MS_OP_GET_ITER, 0, 0, 0);
  int iteratorSlot = msCompilerAllocHiddenLocal(c);
  if (iteratorSlot < 0 || c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)iteratorSlot, 0, -1);
  msCompilerPushScope(c);
  if (c->sticky != MS_OK) {
    c->fn->scope.localCount = savedLocals;
    c->fn->stackDepth = baseDepth;
    return;
  }
  MsOpCode buildOp = node->kind == MS_AST_LIST_COMP ? MS_OP_BUILD_LIST
      : node->kind == MS_AST_DICT_COMP ? MS_OP_BUILD_DICT : MS_OP_BUILD_SET;
  msCompilerEmitABC(c, buildOp, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)iteratorSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)iteratorSlot, 0, -1);
  msCompilerCompileComprehensionLevel(c, node, 0, 1);
  if (c->sticky == MS_OK) {
    MS_ASSERT(c->fn->stackDepth == baseDepth + 1);
  } else {
    c->fn->stackDepth = baseDepth;
  }
  msCompilerPopScope(c);
  c->fn->scope.localCount = savedLocals;
}

static void msCompilerCompileContainer(struct MsCompiler* c, const struct MsAst* node) {
  bool isDict = node->kind == MS_AST_DICT_LIT;
  size_t count = node->as.block.count;
  MS_ASSERT(!isDict || count % 2 == 0);
  size_t items = isDict ? count / 2 : count;
  if (items > 255) {
    msCompilerReport(c, node, 312, "more than 255 container items");
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    return;
  }
  for (size_t i = 0; i < count; ++i) {
    msCompilerCompileExpr(c, node->as.block.items[i]);
  }
  msCompilerEmitABC(c, isDict ? MS_OP_BUILD_DICT : MS_OP_BUILD_LIST, (uint8_t)items, 0, 1 - (int)count);
}

static void msCompilerCompileSliceParts(struct MsCompiler* c, const struct MsAst* node) {
  msCompilerCompileExpr(c, node->as.slice.target);
  const struct MsAst* parts[] = {node->as.slice.start, node->as.slice.stop, node->as.slice.step};
  for (size_t i = 0; i < MS_ARRAY_LEN(parts); ++i) {
    if (parts[i] == NULL) {
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    } else {
      msCompilerCompileExpr(c, parts[i]);
    }
  }
}

void msCompilerCompileExpr(struct MsCompiler* c, const struct MsAst* node) {
  if (!msCompilerEnterNode(c, node)) {
    return;
  }
  switch (node->kind) {
    case MS_AST_INT:
      msCompilerEmitIntLiteral(c, node);
      break;
    case MS_AST_FLOAT:
      msCompilerEmitFloatLiteral(c, node);
      break;
    case MS_AST_STRING:
    case MS_AST_RAW_STRING:
      msCompilerEmitStringLiteral(c, node);
      break;
    case MS_AST_BOOL:
      msCompilerEmitABC(c, node->as.boolLit.value ? MS_OP_LOAD_TRUE : MS_OP_LOAD_FALSE, 0, 0, 1);
      break;
    case MS_AST_NIL:
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
      break;
    case MS_AST_FSTRING:
      msFstringCompile(c, node);
      break;
    case MS_AST_LIST_LIT:
    case MS_AST_DICT_LIT:
      msCompilerCompileContainer(c, node);
      break;
    case MS_AST_LIST_COMP:
    case MS_AST_DICT_COMP:
    case MS_AST_SET_COMP:
      msCompilerCompileComprehension(c, node);
      break;
    case MS_AST_IDENT: {
      if (msCompilerIsSuper(node)) {
        msCompilerReport(c, node, 307, "super is only valid as super.name(args) inside an instance method");
        msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
        break;
      }
      struct MsString* name = msCompilerNameFromSlice(c, node->as.literal.start, node->as.literal.length);
      if (name != NULL) {
        msCompilerEmitLoadName(c, name);
      }
      break;
    }
    case MS_AST_UNARY: {
      struct MsConstValue folded;
      if (msCompilerEvalConst(c, node, 0, &folded)) {
        msCompilerEmitConst(c, &folded);
      } else if (c->sticky == MS_OK) {
        msCompilerCompileUnary(c, node);
      }
      break;
    }
    case MS_AST_BINARY: {
      struct MsConstValue folded;
      if (msCompilerEvalConst(c, node, 0, &folded)) {
        msCompilerEmitConst(c, &folded);
      } else if (c->sticky == MS_OK) {
        msCompilerCompileBinary(c, node);
      }
      break;
    }
    case MS_AST_LOGICAL:
      msCompilerCompileLogical(c, node);
      break;
    case MS_AST_CONDITIONAL:
      msCompilerCompileConditional(c, node);
      break;
    case MS_AST_COMPARE_CHAIN:
      msCompilerCompileComparison(c, node);
      break;
    case MS_AST_CALL:
      msCompilerCompileCall(c, node, false);
      break;
    case MS_AST_ATTR: {
      msCompilerCompileExpr(c, node->as.attr.target);
      int index = msCompilerAttrNameIndex(c, node);
      if (index >= 0 && c->sticky == MS_OK) {
        msCompilerEmitABC(c, MS_OP_GET_ATTR, 0, (uint16_t)index, 0);
      }
      break;
    }
    case MS_AST_INDEX:
      msCompilerCompileExpr(c, node->as.index.target);
      msCompilerCompileExpr(c, node->as.index.index);
      msCompilerEmitABC(c, MS_OP_INDEX, 0, 0, -1);
      break;
    case MS_AST_SLICE:
      msCompilerCompileSliceParts(c, node);
      msCompilerEmitABC(c, MS_OP_SLICE, 0, 0, -3);
      break;
    case MS_AST_LAMBDA:
      msCompilerCompileFunction(c, node);
      break;
    default:
      msCompilerReport(c, node, 307, "expression construct is not implemented in task 07");
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
      break;
  }
  --c->nodeDepth;
}

static void msCompilerCompileIf(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  msCompilerCompileExpr(c, node->as.ifStmt.cond);
  msProtoSetLine(&c->fn->builder, node->line);
  int elseJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
  msCompilerCompileStmt(c, node->as.ifStmt.thenBlock);
  if (node->as.ifStmt.elseBranch != NULL) {
    msProtoSetLine(&c->fn->builder, node->line);
    int endJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    msCompilerPatchToCurrent(c, elseJump, baseDepth);
    msCompilerCompileStmt(c, node->as.ifStmt.elseBranch);
    msCompilerPatchToCurrent(c, endJump, baseDepth);
  } else {
    msCompilerPatchToCurrent(c, elseJump, baseDepth);
  }
}

static void msCompilerCompileWhile(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  int loopHead = msCompilerCurrentPc(c);
  if (!msCompilerLoopEnter(c, loopHead, true, c->fn->scope.scopeDepth)) {
    return;
  }
  msCompilerCompileExpr(c, node->as.whileStmt.cond);
  msProtoSetLine(&c->fn->builder, node->line);
  int exitJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
  msCompilerCompileStmt(c, node->as.whileStmt.body);
  msProtoSetLine(&c->fn->builder, node->line);
  msCompilerEmitBackEdge(c, loopHead);
  msCompilerLoopLeave(c, exitJump, baseDepth);
}

static void msCompilerCompileBareFor(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  int loopHead = msCompilerCurrentPc(c);
  if (!msCompilerLoopEnter(c, loopHead, true, c->fn->scope.scopeDepth)) {
    return;
  }
  msCompilerCompileStmt(c, node->as.forStmt.body);
  msProtoSetLine(&c->fn->builder, node->line);
  msCompilerEmitBackEdge(c, loopHead);
  msCompilerLoopLeave(c, -1, baseDepth);
}

static void msCompilerCompileForIn(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  const struct MsAstList* targets = &node->as.forStmt.targets;
  if (targets->count == 0 || targets->count > 255) {
    msCompilerReport(c, node, 306, "invalid for-in target count");
    return;
  }
  msCompilerCompileExpr(c, node->as.forStmt.iterable);
  msCompilerEmitABC(c, MS_OP_GET_ITER, 0, 0, 0);
  msCompilerPushScope(c);
  if (c->sticky != MS_OK) {
    return;
  }
  int targetScopeDepth = c->fn->scope.scopeDepth;
  for (size_t i = 0; i < targets->count; ++i) {
    const struct MsAst* target = msCompilerTargetIdent(targets->items[i]);
    if (target == NULL) {
      msCompilerReport(c, targets->items[i], 301, "for-in target must be an identifier");
      return;
    }
    struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
    if (name == NULL || msCompilerDeclareLocal(c, name) < 0) {
      return;
    }
  }
  int loopHead = msCompilerCurrentPc(c);
  if (!msCompilerLoopEnter(c, loopHead, false, targetScopeDepth - 1)) {
    msCompilerPopScope(c);
    return;
  }
  msProtoSetLine(&c->fn->builder, node->line);
  int exhaustedJump = msCompilerEmitJumpPlaceholder(c, MS_OP_ITER_NEXT);
  int starIndex = msCompilerStarTarget(targets);
  if (targets->count == 1 && starIndex < 0) {
    const struct MsAst* target = msCompilerTargetIdent(targets->items[0]);
    struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start, target->as.literal.length);
    if (name != NULL) {
      msCompilerEmitStoreName(c, name);
    }
  } else {
    msCompilerEmitABC(c, MS_OP_UNPACK, (uint8_t)targets->count,
        starIndex < 0 ? MS_UNPACK_NO_STAR : (uint16_t)starIndex, (int)targets->count - 1);
    for (size_t i = targets->count; i > 0; --i) {
      const struct MsAst* target = msCompilerTargetIdent(targets->items[i - 1]);
      struct MsString* name = msCompilerNameFromSlice(c, target->as.literal.start,
          target->as.literal.length);
      if (name != NULL) {
        msCompilerEmitStoreName(c, name);
      }
    }
  }
  msCompilerCompileStmt(c, node->as.forStmt.body);
  msCompilerResolveContinues(c, baseDepth + 1);
  int capturedBase = msScopeCapturedBaseAtDepth(&c->fn->scope, targetScopeDepth);
  if (capturedBase >= 0) {
    msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)capturedBase, 0, 0);
  }
  msProtoSetLine(&c->fn->builder, node->line);
  msCompilerEmitBackEdge(c, loopHead);

  struct MsLoopContext* loop = &c->fn->loops[c->fn->loopDepth - 1];
  for (int i = 0; i < loop->breaks.count; ++i) {
    msCompilerPatchToCurrent(c, loop->breaks.pcs[i], baseDepth + 1);
  }
  msCompilerPatchListDestroy(&loop->breaks);
  MS_ASSERT(loop->continues.count == 0);
  msCompilerEmitABC(c, MS_OP_POP, 1, 0, -1);
  msCompilerPatchToCurrent(c, exhaustedJump, baseDepth);
  msCompilerPopScope(c);
  msCompilerPatchListDestroy(&loop->continues);
  --c->fn->loopDepth;
}

static void msCompilerCompileFor(struct MsCompiler* c, const struct MsAst* node) {
  if (node->as.forStmt.forKind == MS_FOR_BARE) {
    msCompilerCompileBareFor(c, node);
    return;
  }
  if (node->as.forStmt.forKind == MS_FOR_IN) {
    msCompilerCompileForIn(c, node);
    return;
  }
  if (node->as.forStmt.forKind != MS_FOR_CLAUSE) {
    msCompilerReport(c, node, 307, "unsupported for statement");
    return;
  }
  int baseDepth = c->fn->stackDepth;
  msCompilerPushScope(c);
  if (c->sticky != MS_OK) {
    return;
  }
  msCompilerCompileStmt(c, node->as.forStmt.init);
  int loopHead = msCompilerCurrentPc(c);
  if (!msCompilerLoopEnter(c, loopHead, false, c->fn->scope.scopeDepth - 1)) {
    msCompilerPopScope(c);
    return;
  }
  msCompilerCompileExpr(c, node->as.forStmt.cond);
  msProtoSetLine(&c->fn->builder, node->line);
  int exitJump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
  msCompilerCompileStmt(c, node->as.forStmt.body);
  msCompilerResolveContinues(c, baseDepth);
  msCompilerCompileStmt(c, node->as.forStmt.post);
  msProtoSetLine(&c->fn->builder, node->line);
  msCompilerEmitBackEdge(c, loopHead);
  msCompilerPopScope(c);
  msCompilerLoopLeave(c, exitJump, baseDepth);
}

static void msCompilerCompileGlobal(struct MsCompiler* c, const struct MsAst* node) {
  for (size_t i = 0; i < node->as.globalStmt.names.count && c->sticky == MS_OK; ++i) {
    const struct MsAst* item = node->as.globalStmt.names.items[i];
    struct MsString* name = msCompilerNameFromSlice(c,
        item->as.literal.start, item->as.literal.length);
    if (name == NULL) {
      return;
    }
    bool isNewModuleGlobal = c->fn->isModule
        && !msScopeIsMarkedGlobal(&c->fn->scope, name);
    MsResult result = msScopeMarkGlobal(&c->fn->scope, name);
    if (result == MS_ERROR_SYNTAX) {
      msCompilerFailName(c, item, result, 304,
          "name '%s' is local before global declaration", name);
    } else if (result != MS_OK) {
      msCompilerFail(c, item, result, 0, "out of memory");
    } else if (isNewModuleGlobal) {
      msCompilerAddPendingGlobalDecl(c, name);
    }
  }
}

static void msCompilerCompileDel(struct MsCompiler* c, const struct MsAst* node) {
  for (size_t i = 0; i < node->as.delStmt.targets.count; ++i) {
    const struct MsAst* target = node->as.delStmt.targets.items[i];
    if (target->kind == MS_AST_INDEX) {
      msCompilerCompileExpr(c, target->as.index.target);
      msCompilerCompileExpr(c, target->as.index.index);
      msCompilerEmitABC(c, MS_OP_DEL_INDEX, 0, 0, -2);
      continue;
    }
    if (target->kind == MS_AST_SLICE) {
      msCompilerCompileSliceParts(c, target);
      msCompilerEmitABC(c, MS_OP_DEL_SLICE, 0, 0, -4);
      continue;
    }
    if (target->kind != MS_AST_ATTR) {
      msCompilerReport(c, target, 307, "only attribute, index and slice deletion are implemented");
      continue;
    }
    msCompilerCompileExpr(c, target->as.attr.target);
    int index = msCompilerAttrNameIndex(c, target);
    if (index >= 0 && c->sticky == MS_OK) {
      msCompilerEmitABC(c, MS_OP_DEL_ATTR, 0, (uint16_t)index, -1);
    }
  }
}

static void msCompilerCompileCleanupCopy(struct MsCompiler* c, struct MsTryContext* context) {
  bool disabled = context->disabled;
  context->disabled = true;
  if (context->finallyBlock != NULL) {
    msCompilerCompileStmt(c, context->finallyBlock);
  } else {
    msCompilerCompileWithExit(c, context->exitSlot);
  }
  context->disabled = disabled;
}

static void msCompilerEmitCloseSlots(struct MsCompiler* c, const struct MsControlCompletion* completion) {
  for (int i = 0; i < completion->closeCount; ++i) {
    msCompilerEmitABC(c, MS_OP_CLOSE_UPVALS, (uint8_t)completion->closeSlots[i], 0, 0);
  }
}

static void msCompilerContinueCompletion(struct MsCompiler* c, struct MsTryContext* context,
    const struct MsControlCompletion* completion) {
  struct MsTryContext* target = msCompilerFindCleanupFrom(context->parent);
  if (target != NULL) {
    struct MsControlCompletion next = *completion;
    next.next = NULL;
    if (next.kind == MS_CONTROL_RETURN && next.valueSlot != target->returnSlot) {
      msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)next.valueSlot, 0, 1);
      msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)target->returnSlot, 0, -1);
      next.valueSlot = target->returnSlot;
    }
    next.jumpPc = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    (void)msCompilerQueueCompletion(c, target, &next);
    return;
  }
  if (completion->kind == MS_CONTROL_RETURN) {
    msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)completion->valueSlot, 0, 1);
    msCompilerEmitABC(c, MS_OP_RETURN, 0, 0, -1);
    return;
  }
  MS_ASSERT(completion->loopIndex >= 0 && completion->loopIndex < c->fn->loopDepth);
  struct MsLoopContext* loop = &c->fn->loops[completion->loopIndex];
  msCompilerEmitCloseSlots(c, completion);
  if (completion->kind == MS_CONTROL_BREAK) {
    int jump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    msCompilerPatchListAppend(c, &loop->breaks, jump);
  } else if (loop->continueIsHead) {
    msCompilerEmitBackEdge(c, loop->loopHead);
  } else {
    int jump = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    msCompilerPatchListAppend(c, &loop->continues, jump);
  }
}

static void msCompilerCompileCompletions(struct MsCompiler* c, struct MsTryContext* context,
    int baseDepth) {
  struct MsControlCompletion* completion = context->completions;
  context->completions = NULL;
  while (completion != NULL) {
    struct MsControlCompletion* next = completion->next;
    msCompilerPatchToCurrent(c, completion->jumpPc, baseDepth);
    msCompilerCompileCleanupCopy(c, context);
    msCompilerContinueCompletion(c, context, completion);
    msFree(completion);
    completion = next;
  }
}

static void msCompilerCompileExceptBody(struct MsCompiler* c, const struct MsAst* clause, int excSlot) {
  int oldDepth = c->fn->scope.scopeDepth;
  msCompilerPushScope(c);
  if (c->fn->scope.scopeDepth == oldDepth) {
    return;
  }
  if (clause->as.exceptClause.name != NULL) {
    struct MsString* name = msCompilerNameFromSlice(c, clause->as.exceptClause.name,
        clause->as.exceptClause.nameLen);
    if (name != NULL) {
      int slot = msCompilerDeclareLocal(c, name);
      if (slot >= 0) {
        msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)excSlot, 0, 1);
        msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
      }
    }
  }
  const struct MsAst* body = clause->as.exceptClause.body;
  for (size_t i = 0; i < body->as.block.count && c->sticky == MS_OK; ++i) {
    msCompilerCompileStmt(c, body->as.block.items[i]);
  }
  msCompilerPopScope(c);
}

static void msCompilerCompileWithExit(struct MsCompiler* c, int exitSlot) {
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)exitSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  msCompilerEmitABC(c, MS_OP_CALL, 3, 0, -3);
  msCompilerEmitABC(c, MS_OP_POP, 1, 0, -1);
}

static void msCompilerCompileWith(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  int managerSlot = msCompilerAllocHiddenLocal(c);
  int exitSlot = msCompilerAllocHiddenLocal(c);
  int excSlot = msCompilerAllocHiddenLocal(c);
  int returnSlot = msCompilerAllocHiddenLocal(c);
  if (managerSlot < 0 || exitSlot < 0 || excSlot < 0 || returnSlot < 0) {
    return;
  }
  msCompilerCompileExpr(c, node->as.withStmt.context);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)managerSlot, 0, -1);

  struct MsString* exitName = msCompilerNameFromSlice(c, "__exit__", 8);
  int exitIndex = exitName != NULL
      ? msProtoAddConst(&c->fn->builder, (struct MsObject*)exitName)
      : -1;
  if (exitIndex < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)managerSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_GET_ATTR, 0, (uint16_t)exitIndex, 0);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)exitSlot, 0, -1);

  struct MsString* enterName = msCompilerNameFromSlice(c, "__enter__", 9);
  int enterIndex = enterName != NULL
      ? msProtoAddConst(&c->fn->builder, (struct MsObject*)enterName)
      : -1;
  if (enterIndex < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)managerSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_LOAD_METHOD, 0, (uint16_t)enterIndex, 1);
  msCompilerEmitABC(c, MS_OP_CALL_METHOD, 0, 0, -1);
  if (node->as.withStmt.name != NULL) {
    struct MsString* name = msCompilerNameFromSlice(c,
        node->as.withStmt.name, node->as.withStmt.nameLen);
    if (name == NULL) {
      return;
    }
    bool isDuplicate = msScopeHasLocalAtDepth(&c->fn->scope, name)
        || (c->fn->isModule && c->fn->scope.scopeDepth == 0 && msScopeIsMarkedGlobal(&c->fn->scope, name));
    if (isDuplicate) {
      msCompilerFailName(c, node, MS_ERROR_SYNTAX, 307, "name '%s' is already declared", name);
      return;
    }
    msCompilerBindName(c, node->as.withStmt.name, node->as.withStmt.nameLen, node);
  } else {
    msCompilerEmitABC(c, MS_OP_POP, 1, 0, -1);
  }

  struct MsTryContext context = {
    .parent = c->fn->tryContext,
    .returnSlot = returnSlot,
    .exitSlot = exitSlot,
  };
  c->fn->tryContext = &context;
  int tryStart = msCompilerCurrentPc(c);
  msCompilerCompileStmt(c, node->as.withStmt.body);
  int tryEnd = msCompilerCurrentPc(c);
  msCompilerSetSourceNode(c, node);
  msCompilerCompileWithExit(c, exitSlot);
  int normalExit = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);

  int handlerPc = msCompilerCurrentPc(c);
  msCompilerEmitABC(c, MS_OP_LOAD_LOCAL, (uint8_t)exitSlot, 0, 1);
  msCompilerEmitABC(c, MS_OP_EXC_INFO, (uint8_t)excSlot, 0, 3);
  msCompilerEmitABC(c, MS_OP_CALL, 3, 0, -3);
  int suppress = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_TRUE);
  msCompilerEmitABC(c, MS_OP_RERAISE, (uint8_t)excSlot, 0, 0);
  int handlerEndPc = msCompilerCurrentPc(c);
  struct MsTryBlock handlerGuard = {
    .pcStart = (uint32_t)handlerPc,
    .pcEnd = (uint32_t)handlerEndPc,
    .handlerPc = MS_PROTO_PC_NONE,
    .finallyPc = MS_PROTO_PC_NONE,
    .excSlot = (uint16_t)excSlot,
    .pendingSlot = MS_NO_SLOT,
  };
  if (msProtoAddTryBlockEntry(&c->fn->builder, &handlerGuard) != MS_OK) {
    msCompilerSyncBuilder(c);
  }
  struct MsTryBlock entry = {
    .pcStart = (uint32_t)tryStart,
    .pcEnd = (uint32_t)tryEnd,
    .handlerPc = (uint32_t)handlerPc,
    .finallyPc = MS_PROTO_PC_NONE,
    .excSlot = (uint16_t)excSlot,
    .pendingSlot = MS_NO_SLOT,
  };
  if (msProtoAddTryBlockEntry(&c->fn->builder, &entry) != MS_OK) {
    msCompilerSyncBuilder(c);
  }
  msCompilerCompileCompletions(c, &context, baseDepth);
  msCompilerPatchToCurrent(c, normalExit, baseDepth);
  msCompilerPatchToCurrent(c, suppress, baseDepth);
  c->fn->tryContext = context.parent;
  c->fn->stackDepth = baseDepth;
}

static void msCompilerCompileTry(struct MsCompiler* c, const struct MsAst* node) {
  int baseDepth = c->fn->stackDepth;
  bool hasExcepts = node->as.tryStmt.excepts.count > 0;
  bool hasFinally = node->as.tryStmt.finallyBlock != NULL;
  int excSlot = hasExcepts ? msCompilerAllocHiddenLocal(c) : -1;
  int pendingSlot = hasFinally ? msCompilerAllocHiddenLocal(c) : -1;
  int typeSlot = hasExcepts ? msCompilerAllocHiddenLocal(c) : -1;
  int returnSlot = hasFinally ? msCompilerAllocHiddenLocal(c) : -1;
  if ((hasExcepts && (excSlot < 0 || typeSlot < 0))
      || (hasFinally && (pendingSlot < 0 || returnSlot < 0))) {
    return;
  }
  struct MsTryContext context = {
    .parent = c->fn->tryContext,
    .finallyBlock = node->as.tryStmt.finallyBlock,
    .returnSlot = returnSlot,
    .exitSlot = -1,
  };
  c->fn->tryContext = &context;
  struct MsJumpPatchList exits = {0};
  int tryStart = msCompilerCurrentPc(c);
  msCompilerCompileStmt(c, node->as.tryStmt.body);
  int tryEnd = msCompilerCurrentPc(c);
  if (context.finallyBlock != NULL) {
    msCompilerCompileCleanupCopy(c, &context);
  }
  int normalExit = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
  msCompilerPatchListAppend(c, &exits, normalExit);

  int finallyPc = context.finallyBlock != NULL ? msCompilerCurrentPc(c) : -1;
  if (context.finallyBlock != NULL) {
    msCompilerCompileCleanupCopy(c, &context);
    msCompilerEmitABC(c, MS_OP_RERAISE, (uint8_t)pendingSlot, 0, 0);
  }

  int handlerPc = hasExcepts ? msCompilerCurrentPc(c) : -1;
  for (size_t clauseIndex = 0; clauseIndex < node->as.tryStmt.excepts.count && c->sticky == MS_OK;
      ++clauseIndex) {
    int clauseStart = msCompilerCurrentPc(c);
    const struct MsAst* clause = node->as.tryStmt.excepts.items[clauseIndex];
    const struct MsAstList* types = &clause->as.exceptClause.typeExprs;
    size_t typeCount = types->count;
    if (clause->as.exceptClause.typeExpr != NULL || typeCount == 0) {
      typeCount = 1;
    }
    struct MsJumpPatchList matched = {0};
    int nextClause = -1;
    for (size_t typeIndex = 0; typeIndex < typeCount && c->sticky == MS_OK; ++typeIndex) {
      if (clause->as.exceptClause.typeExpr == NULL && types->count == 0) {
        msCompilerEmitConstObject(c,
            (struct MsObject*)msExceptionTypeOf(c->state, MS_EXC_EXCEPTION));
      } else {
        const struct MsAst* typeExpr = types->count > 0
            ? types->items[typeIndex]
            : clause->as.exceptClause.typeExpr;
        msCompilerCompileExpr(c, typeExpr);
      }
      msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)typeSlot, 0, -1);
      msCompilerEmitABC(c, MS_OP_EXCEPTION_MATCH, (uint8_t)excSlot, (uint16_t)typeSlot, 1);
      if (typeIndex + 1 < typeCount) {
        int nextType = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
        int match = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
        msCompilerPatchListAppend(c, &matched, match);
        msCompilerPatchToCurrent(c, nextType, baseDepth);
      } else {
        nextClause = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP_IF_FALSE);
      }
    }
    for (int i = 0; i < matched.count; ++i) {
      msCompilerPatchToCurrent(c, matched.pcs[i], baseDepth);
    }
    msCompilerPatchListDestroy(&matched);
    msCompilerCompileExceptBody(c, clause, excSlot);
    struct MsTryBlock handlerGuard = {
      .pcStart = (uint32_t)clauseStart,
      .pcEnd = (uint32_t)msCompilerCurrentPc(c),
      .handlerPc = MS_PROTO_PC_NONE,
      .finallyPc = finallyPc >= 0 ? (uint32_t)finallyPc : MS_PROTO_PC_NONE,
      .excSlot = (uint16_t)excSlot,
      .pendingSlot = context.finallyBlock != NULL ? (uint16_t)pendingSlot : MS_NO_SLOT,
    };
    if (msProtoAddTryBlockEntry(&c->fn->builder, &handlerGuard) != MS_OK) {
      msCompilerSyncBuilder(c);
    }
    if (context.finallyBlock != NULL) {
      msCompilerCompileCleanupCopy(c, &context);
    }
    int exit = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    msCompilerPatchListAppend(c, &exits, exit);
    msCompilerPatchToCurrent(c, nextClause, baseDepth);
  }

  if (hasExcepts) {
    if (context.finallyBlock != NULL) {
      msCompilerEmitABC(c, MS_OP_MOVE, (uint8_t)pendingSlot, (uint16_t)excSlot, 0);
      msCompilerEmitBackEdge(c, finallyPc);
    } else {
      msCompilerEmitABC(c, MS_OP_RERAISE, (uint8_t)excSlot, 0, 0);
    }
  }
  msCompilerCompileCompletions(c, &context, baseDepth);
  for (int i = 0; i < exits.count; ++i) {
    msCompilerPatchToCurrent(c, exits.pcs[i], baseDepth);
  }
  msCompilerPatchListDestroy(&exits);
  struct MsTryBlock entry = {
    .pcStart = (uint32_t)tryStart,
    .pcEnd = (uint32_t)tryEnd,
    .handlerPc = hasExcepts ? (uint32_t)handlerPc : MS_PROTO_PC_NONE,
    .finallyPc = finallyPc >= 0 ? (uint32_t)finallyPc : MS_PROTO_PC_NONE,
    .excSlot = hasExcepts ? (uint16_t)excSlot : MS_NO_SLOT,
    .pendingSlot = context.finallyBlock != NULL ? (uint16_t)pendingSlot : MS_NO_SLOT,
  };
  if (msProtoAddTryBlockEntry(&c->fn->builder, &entry) != MS_OK) {
    msCompilerSyncBuilder(c);
  }
  c->fn->tryContext = context.parent;
  c->fn->stackDepth = baseDepth;
}

static void msCompilerCompileRaise(struct MsCompiler* c, const struct MsAst* node) {
  int slot = msCompilerAllocHiddenLocal(c);
  int causeSlot = msCompilerAllocHiddenLocal(c);
  if (slot < 0 || causeSlot < 0) {
    return;
  }
  msCompilerCompileExpr(c, node->as.raiseStmt.value);
  msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
  uint16_t encodedCause = 0;
  if (node->as.raiseStmt.fromValue != NULL && c->sticky == MS_OK) {
    msCompilerCompileExpr(c, node->as.raiseStmt.fromValue);
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)causeSlot, 0, -1);
    encodedCause = (uint16_t)causeSlot + 1;
  }
  msCompilerEmitABC(c, MS_OP_RAISE, (uint8_t)slot, encodedCause, 0);
}

static char* msCompilerImportPathText(struct MsCompiler* c, const char* path, size_t pathLen,
    size_t* outLen) {
  if (pathLen >= 2 && path[0] == '`') {
    *outLen = pathLen - 2;
    char* decoded = msAlloc(*outLen + 1);
    if (decoded != NULL) {
      memcpy(decoded, path + 1, *outLen);
      decoded[*outLen] = '\0';
    }
    return decoded;
  }
  if (pathLen >= 2 && path[0] == '"') {
    char* decoded = NULL;
    MsResult result = msLexerUnescape(path + 1, pathLen - 2, &decoded, outLen);
    if (result != MS_OK) {
      msCompilerFail(c, c->fn->currentNode, result, result == MS_ERROR_OOM ? 0 : 307,
          result == MS_ERROR_OOM ? "out of memory" : "string decoding failed");
      return NULL;
    }
    return decoded;
  }
  *outLen = pathLen;
  char* decoded = msAlloc(pathLen + 1);
  if (decoded != NULL) {
    memcpy(decoded, path, pathLen);
    decoded[pathLen] = '\0';
  }
  return decoded;
}

static int msCompilerImportPathConst(struct MsCompiler* c, const char* path, size_t pathLen) {
  struct MsString* string = msStringNew(c->heap, path, pathLen);
  if (string == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
    return -1;
  }
  int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)string);
  if (index < 0 || index > UINT8_MAX) {
    if (index > UINT8_MAX) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_SYNTAX, 312, "too many constants");
    } else {
      msCompilerSyncBuilder(c);
    }
    return -1;
  }
  return index;
}

static void msCompilerDeclareImportBinding(struct MsCompiler* c, const struct MsAst* nameNode) {
  struct MsString* name = msCompilerNameFromSlice(c, nameNode->as.literal.start, nameNode->as.literal.length);
  if (name == NULL) {
    return;
  }
  if (msScopeIsMarkedGlobal(&c->fn->scope, name)) {
    return;
  }
  if (c->fn->isModule && c->fn->scope.scopeDepth == 0) {
    if (msScopeMarkGlobal(&c->fn->scope, name) != MS_OK) {
      msCompilerFail(c, nameNode, MS_ERROR_OOM, 0, "out of memory");
    }
    return;
  }
  if (!msScopeHasLocalAtDepth(&c->fn->scope, name)) {
    (void)msCompilerDeclareLocal(c, name);
  }
}

static int msCompilerImportNamesConst(struct MsCompiler* c, const struct MsAstList* names) {
  struct MsList* list = (struct MsList*)msObjectAlloc(c->heap, MS_TYPE_LIST, sizeof(*list));
  if (list == NULL) {
    msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
    return -1;
  }
  list->items = NULL;
  list->len = 0;
  list->capacity = 0;
  int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)list);
  if (index < 0) {
    msCompilerSyncBuilder(c);
    return -1;
  }
  if (names->count > 0) {
    if (names->count > SIZE_MAX / sizeof(*list->items)) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return -1;
    }
    list->items = msAlloc(names->count * sizeof(*list->items));
    if (list->items == NULL) {
      msCompilerFail(c, c->fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      return -1;
    }
    list->capacity = (int64_t)names->count;
  }
  for (size_t i = 0; i < names->count; ++i) {
    const struct MsAst* nameNode = names->items[i];
    list->items[i] = (struct MsObject*)msCompilerNameFromSlice(c,
        nameNode->as.literal.start, nameNode->as.literal.length);
    if (list->items[i] == NULL) {
      return -1;
    }
    ++list->len;
  }
  return index;
}

static void msCompilerCompileImport(struct MsCompiler* c, const struct MsAst* node) {
  bool fromImport = node->kind == MS_AST_FROM_IMPORT;
  const char* rawPath = fromImport ? node->as.fromImport.path : node->as.importStmt.path;
  size_t rawPathLen = fromImport ? node->as.fromImport.pathLen : node->as.importStmt.pathLen;
  size_t pathLen = 0;
  char* path = msCompilerImportPathText(c, rawPath, rawPathLen, &pathLen);
  if (path == NULL) {
    if (c->sticky == MS_OK) {
      msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
    }
    return;
  }
  int pathIndex = msCompilerImportPathConst(c, path, pathLen);
  if (pathIndex < 0) {
    msFree(path);
    return;
  }
  if (fromImport) {
    const struct MsAstList* names = &node->as.fromImport.names;
    for (size_t i = 0; i < names->count; ++i) {
      msCompilerDeclareImportBinding(c, names->items[i]);
    }
    int namesIndex = msCompilerImportNamesConst(c, names);
    if (c->sticky != MS_OK || namesIndex < 0) {
      msFree(path);
      return;
    }
    msCompilerEmitABC(c, MS_OP_IMPORT_FROM, (uint8_t)pathIndex, (uint16_t)namesIndex, (int)names->count);
    for (size_t i = names->count; i > 0; --i) {
      const struct MsAst* nameNode = names->items[i - 1];
      struct MsString* name = msCompilerNameFromSlice(c, nameNode->as.literal.start, nameNode->as.literal.length);
      if (name != NULL) {
        msCompilerEmitStoreName(c, name);
      }
    }
    msFree(path);
    return;
  }

  const char* alias = node->as.importStmt.alias;
  size_t aliasLen = node->as.importStmt.aliasLen;
  if (alias == NULL) {
    alias = path;
    for (size_t i = 0; i < pathLen; ++i) {
      if (path[i] == '/' || path[i] == '\\') {
        alias = path + i + 1;
      }
    }
    aliasLen = pathLen - (size_t)(alias - path);
  }
  struct MsAst nameNode = {
      .kind = MS_AST_IDENT,
      .line = node->line,
      .column = node->column,
  };
  nameNode.as.literal.start = alias;
  nameNode.as.literal.length = aliasLen;
  msCompilerDeclareImportBinding(c, &nameNode);
  if (c->sticky == MS_OK) {
    msCompilerEmitABC(c, MS_OP_IMPORT, (uint8_t)pathIndex, 0, 1);
    struct MsString* name = msCompilerNameFromSlice(c, alias, aliasLen);
    if (name != NULL) {
      msCompilerEmitStoreName(c, name);
    }
  }
  msFree(path);
}

static void msCompilerCompileStmt(struct MsCompiler* c, const struct MsAst* node) {
  if (!msCompilerEnterNode(c, node)) {
    return;
  }
  switch (node->kind) {
    case MS_AST_SOURCE_FILE:
      for (size_t i = 0; i < node->as.block.count && c->sticky == MS_OK; ++i) {
        const struct MsAst* statement = node->as.block.items[i];
        c->fn->replPrint = (c->flags & MS_COMPILE_REPL) != 0
            && i + 1 == node->as.block.count && statement->kind == MS_AST_EXPR_STMT;
        msCompilerCompileStmt(c, statement);
        c->fn->replPrint = false;
      }
      break;
    case MS_AST_EXPR_STMT: {
      bool print = c->fn->isModule && c->fn->replPrint;
      c->fn->replPrint = false;
      msCompilerCompileExpr(c, node->as.exprStmt.expr);
      if (print) {
        msCompilerEmitABC(c, MS_OP_PRINT_EXPR, 0, 0, -1);
      } else if (c->sticky == MS_OK) {
        int slot = msCompilerDiscardSlot(c);
        if (slot >= 0) {
          msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
        }
      }
      break;
    }
    case MS_AST_DECL:
    case MS_AST_ASSIGN:
      msCompilerCompileDeclOrAssign(c, node);
      break;
    case MS_AST_AUG_ASSIGN:
      msCompilerCompileAugAssign(c, node);
      break;
    case MS_AST_INC_DEC:
      msCompilerCompileIncDec(c, node);
      break;
    case MS_AST_BLOCK: {
      int oldDepth = c->fn->scope.scopeDepth;
      msCompilerPushScope(c);
      if (c->fn->scope.scopeDepth != oldDepth) {
        for (size_t i = 0; i < node->as.block.count && c->sticky == MS_OK; ++i) {
          msCompilerCompileStmt(c, node->as.block.items[i]);
        }
        msCompilerPopScope(c);
      }
      break;
    }
    case MS_AST_IF:
      msCompilerCompileIf(c, node);
      break;
    case MS_AST_WHILE:
      msCompilerCompileWhile(c, node);
      break;
    case MS_AST_FOR:
      msCompilerCompileFor(c, node);
      break;
    case MS_AST_TRY:
      msCompilerCompileTry(c, node);
      break;
    case MS_AST_WITH:
      msCompilerCompileWith(c, node);
      break;
    case MS_AST_GLOBAL:
      msCompilerCompileGlobal(c, node);
      break;
    case MS_AST_DEL:
      msCompilerCompileDel(c, node);
      break;
    case MS_AST_PASS:
      break;
    case MS_AST_BREAK:
      msCompilerCompileBreak(c);
      break;
    case MS_AST_CONTINUE:
      msCompilerCompileContinue(c);
      break;
    case MS_AST_RETURN:
      msCompilerCompileReturn(c, node);
      break;
    case MS_AST_RAISE:
      msCompilerCompileRaise(c, node);
      break;
    case MS_AST_IMPORT:
    case MS_AST_FROM_IMPORT:
      msCompilerCompileImport(c, node);
      break;
    case MS_AST_FUNC_DECL:
      msCompilerCompileFunction(c, node);
      break;
    case MS_AST_CLASS_DECL:
      msCompilerCompileClass(c, node);
      break;
    default:
      msCompilerReport(c, node, 307, "statement construct is not implemented in task 07");
      break;
  }
  --c->nodeDepth;
}

static void msCompilerAbortFunc(struct MsCompiler* c) {
  struct MsFuncCtx* fn = c->fn;
  MS_ASSERT(fn != NULL);
  c->fn = fn->parent;
  msProtoBuilderDestroy(&fn->builder);
  msCompilerFreePendingGlobalDecls(fn);
  msScopeCtxDestroy(&fn->scope);
  MS_ASSERT(fn->loopDepth == 0);
  msFree(fn->loops);
  msFree(fn);
}

static struct MsFuncCtx* msCompilerPushFunc(struct MsCompiler* c, const struct MsAst* funcNode) {
  struct MsFuncCtx* fn = msAlloc(sizeof(*fn));
  if (fn == NULL) {
    msCompilerFail(c, funcNode, MS_ERROR_OOM, 0, "out of memory");
    return NULL;
  }
  memset(fn, 0, sizeof(*fn));
  msScopeCtxInit(&fn->scope, funcNode == NULL);
  fn->parent = c->fn;
  fn->funcNode = funcNode;
  fn->currentNode = funcNode;
  fn->isModule = funcNode == NULL;
  msProtoBuilderInit(&fn->builder);
  c->fn = fn;
  fn->isAsync = funcNode != NULL && funcNode->as.func.isAsync;
  fn->builder.proto.isAsync = fn->isAsync;
  struct MsString* protoName;
  if (funcNode == NULL) {
    protoName = msStringFromCStr(c->heap, "<main>");
  } else if (funcNode->kind == MS_AST_LAMBDA) {
    protoName = msStringFromCStr(c->heap, "<lambda>");
  } else {
    protoName = msStringNew(c->heap, funcNode->as.func.name, funcNode->as.func.nameLen);
  }
  if (protoName == NULL) {
    msCompilerFail(c, funcNode, MS_ERROR_OOM, 0, "out of memory");
  } else {
    fn->builder.proto.name = protoName;
  }
  if (c->sourceFile != NULL) {
    fn->builder.proto.sourceFile = msStringFromCStr(c->heap, c->sourceFile);
    if (fn->builder.proto.sourceFile == NULL) {
      msCompilerFail(c, funcNode, MS_ERROR_OOM, 0, "out of memory");
    }
  }
  if (c->sticky != MS_OK) {
    msCompilerAbortFunc(c);
    return NULL;
  }
  return fn;
}

static bool msCompilerHasJumpToEnd(const struct MsFuncCtx* fn) {
  int codeLen = fn->builder.proto.codeLen;
  for (int pc = 0; pc < codeLen; ++pc) {
    uint32_t instruction = fn->builder.proto.code[pc];
    if (msOpFormatOf(msOpDecodeOp(instruction)) != MS_OPFMT_SAX) {
      continue;
    }
    int64_t target = (int64_t)pc + 1 + msOpDecodeSAx(instruction);
    if (target == codeLen) {
      return true;
    }
  }
  return false;
}

static MsResult msCompilerPopFunc(struct MsCompiler* c, struct MsProto** out) {
  struct MsFuncCtx* fn = c->fn;
  struct MsProto* proto = NULL;
  *out = NULL;
  if (c->sticky == MS_OK) {
    int codeLen = fn->builder.proto.codeLen;
    if (codeLen == 0
        || msOpDecodeOp(fn->builder.proto.code[codeLen - 1]) != MS_OP_RETURN
        || msCompilerHasJumpToEnd(fn)) {
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
      msCompilerEmitABC(c, MS_OP_RETURN, 0, 0, -1);
    }
    if (fn->upvalueCount > 0) {
      fn->builder.proto.upvalueDescs = msAlloc((size_t)fn->upvalueCount * sizeof(*fn->upvalues));
      if (fn->builder.proto.upvalueDescs == NULL) {
        msCompilerFail(c, fn->currentNode, MS_ERROR_OOM, 0, "out of memory");
      } else {
        memcpy(fn->builder.proto.upvalueDescs, fn->upvalues,
            (size_t)fn->upvalueCount * sizeof(*fn->upvalues));
        fn->builder.proto.upvalueCount = fn->upvalueCount;
      }
    }
    if (c->sticky == MS_OK) {
      fn->builder.proto.localCount = fn->scope.localMax;
      fn->builder.proto.stackSize = fn->stackMax;
      MsResult result = msProtoBuild(&fn->builder, &proto);
      if (result != MS_OK) {
        msCompilerSyncBuilder(c);
      }
    }
  }
  if (c->sticky == MS_OK) {
    c->fn = fn->parent;
    msCompilerFreePendingGlobalDecls(fn);
    msScopeCtxDestroy(&fn->scope);
    MS_ASSERT(fn->loopDepth == 0);
    msFree(fn->loops);
    msFree(fn);
    *out = proto;
    return MS_OK;
  }
  MsResult result = c->sticky;
  msCompilerAbortFunc(c);
  return result;
}

struct MsParamCounts {
  int ordinary;
  int defaults;
  int varArgs;
  int kwArgs;
};

static bool msCompilerValidateParams(struct MsCompiler* c, const struct MsAst* node,
    struct MsParamCounts* counts) {
  memset(counts, 0, sizeof(*counts));
  if (node->as.func.params.count > MS_SCOPE_MAX_LOCALS) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 306, "too many parameter slots");
    return false;
  }
  bool seenDefault = false;
  for (size_t i = 0; i < node->as.func.params.count; ++i) {
    const struct MsAst* param = node->as.func.params.items[i];
    if (param->kind != MS_AST_PARAM) {
      msCompilerFail(c, param, MS_ERROR_SYNTAX, 307, "invalid parameter node");
      return false;
    }
    switch (param->as.param.paramKind) {
      case MS_PARAM_NORMAL:
        ++counts->ordinary;
        if (param->as.param.defaultValue != NULL) {
          ++counts->defaults;
          seenDefault = true;
        } else if (seenDefault) {
          msCompilerFail(c, param, MS_ERROR_SYNTAX, 313,
              "non-default parameter follows default parameter");
          return false;
        }
        break;
      case MS_PARAM_VARARGS:
        ++counts->varArgs;
        break;
      case MS_PARAM_KWARGS:
        ++counts->kwArgs;
        break;
      default:
        msCompilerFail(c, param, MS_ERROR_SYNTAX, 307, "invalid parameter kind");
        return false;
    }
    if (param->as.param.paramKind != MS_PARAM_NORMAL && param->as.param.defaultValue != NULL) {
      msCompilerFail(c, param, MS_ERROR_SYNTAX, 307, "variadic parameter cannot have a default");
      return false;
    }
  }
  if (counts->varArgs > 1 || counts->kwArgs > 1) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 307, "duplicate variadic parameter");
    return false;
  }
  return true;
}

static void msCompilerCompileReturn(struct MsCompiler* c, const struct MsAst* node) {
  size_t count = node->as.returnStmt.values.count;
  if (count > 255) {
    msCompilerReport(c, node, 312, "more than 255 return values");
    return;
  }
  struct MsTryContext* cleanupTarget = msCompilerFindCleanupFrom(c->fn->tryContext);
  int valueSlot = cleanupTarget != NULL ? cleanupTarget->returnSlot : -1;
  if (count == 0) {
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  } else if (count == 1) {
    const struct MsAst* value = node->as.returnStmt.values.items[0];
    if (value->kind == MS_AST_CALL) {
      if (msCompilerEnterNode(c, value)) {
        msCompilerCompileCall(c, value, cleanupTarget == NULL);
        --c->nodeDepth;
      }
    } else {
      msCompilerCompileExpr(c, value);
    }
  } else {
    for (size_t i = 0; i < count; ++i) {
      msCompilerCompileExpr(c, node->as.returnStmt.values.items[i]);
    }
    msCompilerEmitABC(c, MS_OP_BUILD_LIST, (uint8_t)count, 0, 1 - (int)count);
  }
  if (cleanupTarget != NULL) {
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)valueSlot, 0, -1);
    struct MsControlCompletion completion;
    memset(&completion, 0, sizeof(completion));
    completion.kind = MS_CONTROL_RETURN;
    completion.valueSlot = valueSlot;
    completion.loopIndex = -1;
    completion.jumpPc = msCompilerEmitJumpPlaceholder(c, MS_OP_JUMP);
    (void)msCompilerQueueCompletion(c, cleanupTarget, &completion);
    return;
  }
  msCompilerEmitABC(c, MS_OP_RETURN, 0, 0, -1);
}

static bool msCompilerBuildFunctionProto(struct MsCompiler* c, const struct MsAst* node,
    bool isInstanceMethod, struct MsProto** out) {
  *out = NULL;
  struct MsParamCounts counts = {0};
  if (!msCompilerValidateParams(c, node, &counts)) {
    return false;
  }
  if (node->kind == MS_AST_LAMBDA && counts.defaults != 0) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 307, "lambda parameters cannot have defaults");
    return false;
  }
  if (msCompilerPushFunc(c, node) == NULL) {
    return false;
  }
  c->fn->isInstanceMethod = isInstanceMethod;
  struct MsProto* proto = &c->fn->builder.proto;
  proto->paramCount = counts.ordinary;
  proto->defaultCount = counts.defaults;
  proto->hasVarArgs = counts.varArgs != 0;
  proto->hasKwArgs = counts.kwArgs != 0;
  if (counts.ordinary > 0) {
    proto->paramNames = msAlloc((size_t)counts.ordinary * sizeof(*proto->paramNames));
    if (proto->paramNames == NULL) {
      msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
    } else {
      memset(proto->paramNames, 0, (size_t)counts.ordinary * sizeof(*proto->paramNames));
    }
  }
  int ordinaryIndex = 0;
  for (size_t i = 0; i < node->as.func.params.count && c->sticky == MS_OK; ++i) {
    const struct MsAst* param = node->as.func.params.items[i];
    struct MsString* name = msCompilerNameFromSlice(c, param->as.param.name, param->as.param.nameLen);
    if (name == NULL) {
      break;
    }
    if (param->as.param.paramKind == MS_PARAM_NORMAL) {
      proto->paramNames[ordinaryIndex++] = name;
    }
    msCompilerDeclareLocal(c, name);
  }
  if (node->kind == MS_AST_LAMBDA) {
    msCompilerCompileExpr(c, node->as.func.body);
    msCompilerEmitABC(c, MS_OP_RETURN, 0, 0, -1);
  } else if (node->as.func.body != NULL && node->as.func.body->kind == MS_AST_BLOCK) {
    for (size_t i = 0; i < node->as.func.body->as.block.count && c->sticky == MS_OK; ++i) {
      msCompilerCompileStmt(c, node->as.func.body->as.block.items[i]);
    }
  } else {
    msCompilerReport(c, node, 307, "function body must be a block");
  }
  return msCompilerPopFunc(c, out) == MS_OK;
}

static void msCompilerBindName(struct MsCompiler* c, const char* start, size_t length,
    const struct MsAst* node) {
  struct MsString* name = msCompilerNameFromSlice(c, start, length);
  if (name == NULL) {
    return;
  }
  if (!c->fn->isModule && msScopeIsMarkedGlobal(&c->fn->scope, name)) {
    msCompilerFailName(c, node, MS_ERROR_SYNTAX, 304,
        "name '%s' is global before function declaration", name);
    return;
  }
  if (c->fn->isModule && c->fn->scope.scopeDepth == 0) {
    MsResult result = msScopeMarkGlobal(&c->fn->scope, name);
    if (result == MS_ERROR_OOM) {
      msCompilerFail(c, node, result, 0, "out of memory");
      return;
    }
    if (result != MS_OK) {
      msCompilerFailName(c, node, result, 304,
          "name '%s' is global before function declaration", name);
      return;
    }
    int index = msProtoAddConst(&c->fn->builder, (struct MsObject*)name);
    if (index >= 0) {
      msCompilerEmitABC(c, MS_OP_STORE_GLOBAL, 0, (uint16_t)index, -1);
    } else {
      msCompilerSyncBuilder(c);
    }
    return;
  }
  int slot = msCompilerDeclareLocal(c, name);
  if (slot >= 0) {
    msCompilerEmitABC(c, MS_OP_STORE_LOCAL, (uint8_t)slot, 0, -1);
  }
}

static void msCompilerEmitFunction(struct MsCompiler* c, const struct MsAst* node, bool isInstanceMethod) {
  struct MsProto* child = NULL;
  if (!msCompilerBuildFunctionProto(c, node, isInstanceMethod, &child)) {
    if (node->kind == MS_AST_LAMBDA && c->sticky == MS_OK) {
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    }
    return;
  }
  int index = msProtoAddProto(&c->fn->builder, child);
  if (index < 0) {
    msProtoFree(child);
    msCompilerSyncBuilder(c);
    return;
  }
  for (size_t i = 0; i < node->as.func.params.count && c->sticky == MS_OK; ++i) {
    const struct MsAst* param = node->as.func.params.items[i];
    if (param->as.param.defaultValue != NULL) {
      msCompilerCompileExpr(c, param->as.param.defaultValue);
    }
  }
  MsOpCode op = node->kind == MS_AST_LAMBDA ? MS_OP_MAKE_LAMBDA : MS_OP_MAKE_FUNCTION;
  msCompilerEmitABC(c, op, 0, (uint16_t)index, 1 - child->defaultCount);
}

static void msCompilerCompileFunction(struct MsCompiler* c, const struct MsAst* node) {
  msCompilerEmitFunction(c, node, false);
  if (node->kind == MS_AST_FUNC_DECL && c->sticky == MS_OK) {
    msCompilerBindName(c, node->as.func.name, node->as.func.nameLen, node);
  }
}

static bool msCompilerIsInstanceMethod(const struct MsAst* node) {
  if (node->kind != MS_AST_FUNC_DECL || node->as.func.isStatic) {
    return false;
  }
  if (node->as.func.params.count == 0) {
    return false;
  }
  const struct MsAst* self = node->as.func.params.items[0];
  return self->as.param.paramKind == MS_PARAM_NORMAL && self->as.param.nameLen == 4
      && memcmp(self->as.param.name, "self", 4) == 0;
}

static void msCompilerCompileClass(struct MsCompiler* c, const struct MsAst* node) {
  if (node->as.classDecl.superclass != NULL) {
    msCompilerCompileExpr(c, node->as.classDecl.superclass);
  } else {
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  }
  int methodCount = 0;
  int staticCount = 0;
  for (size_t i = 0; i < node->as.classDecl.body->as.block.count; ++i) {
    const struct MsAst* member = node->as.classDecl.body->as.block.items[i];
    if (member->kind == MS_AST_PASS) {
      continue;
    }
    if (member->kind != MS_AST_FUNC_DECL) {
      msCompilerReport(c, member, 307, "class body only allows methods and pass");
      return;
    }
    if (member->as.func.isStatic) {
      ++staticCount;
      continue;
    }
    ++methodCount;
    if (!msCompilerIsInstanceMethod(member)) {
      msCompilerReport(c, member, 307, "instance method first parameter must be self");
      return;
    }
  }
  if (methodCount > 255) {
    msCompilerReport(c, node, 312, "more than 255 instance methods");
    return;
  }
  for (int pass = 0; pass < 2 && c->sticky == MS_OK; ++pass) {
    for (size_t i = 0; i < node->as.classDecl.body->as.block.count && c->sticky == MS_OK; ++i) {
      const struct MsAst* method = node->as.classDecl.body->as.block.items[i];
      if (method->kind != MS_AST_FUNC_DECL || (pass == 0) == method->as.func.isStatic) {
        continue;
      }
      struct MsString* name = msCompilerNameFromSlice(c, method->as.func.name, method->as.func.nameLen);
      if (name == NULL) {
        return;
      }
      msCompilerEmitConstObject(c, (struct MsObject*)name);
      msCompilerEmitFunction(c, method, !method->as.func.isStatic);
    }
  }
  if (c->sticky != MS_OK) {
    return;
  }
  msCompilerEmitConstObject(c, (struct MsObject*)msIntNew(c->heap, staticCount));
  struct MsString* className = msCompilerNameFromSlice(c, node->as.classDecl.name,
      node->as.classDecl.nameLen);
  if (className == NULL) {
    return;
  }
  int classNameIndex = msProtoAddConst(&c->fn->builder, (struct MsObject*)className);
  if (classNameIndex < 0) {
    msCompilerSyncBuilder(c);
    return;
  }
  msCompilerEmitABC(c, MS_OP_MAKE_CLASS, (uint8_t)methodCount, (uint16_t)classNameIndex,
      -2 * (methodCount + staticCount) - 1);
  msCompilerBindName(c, node->as.classDecl.name, node->as.classDecl.nameLen, node);
}

void msCompilerInit(struct MsCompiler* c, struct MsHeap* heap, struct MsDiagList* diags,
    const char* sourceFile, uint32_t flags) {
  c->heap = heap;
  c->state = NULL;
  c->diags = diags;
  c->sourceFile = sourceFile;
  c->flags = flags;
  c->fn = NULL;
  c->nodeDepth = 0;
  c->sticky = MS_OK;
}

void msCompilerSetState(struct MsCompiler* c, struct MsState* state) {
  c->state = state;
}

void msCompilerDestroy(struct MsCompiler* c) {
  if (c == NULL) {
    return;
  }
  while (c->fn != NULL) {
    msCompilerAbortFunc(c);
  }
  c->heap = NULL;
  c->diags = NULL;
  c->sourceFile = NULL;
}

MsResult msCompilerCompile(struct MsCompiler* c, const struct MsAst* root, struct MsProto** out) {
  if (out == NULL) {
    return MS_ERROR_SYNTAX;
  }
  *out = NULL;
  if (c->fn != NULL || c->sticky != MS_OK) {
    return c->sticky != MS_OK ? c->sticky : MS_ERROR_SYNTAX;
  }
  size_t diagStart = msDiagListCount(c->diags);
  if (msCompilerPushFunc(c, NULL) == NULL) {
    return c->sticky;
  }
  if (root == NULL || root->kind != MS_AST_SOURCE_FILE) {
    msCompilerReport(c, root, 307, "expected a source-file AST");
  } else {
    msCompilerCompileStmt(c, root);
  }
  if (c->sticky == MS_OK && msDiagListCount(c->diags) == diagStart) {
    return msCompilerPopFunc(c, out);
  }
  MsResult result = c->sticky != MS_OK ? c->sticky : MS_ERROR_SYNTAX;
  msCompilerAbortFunc(c);
  return result;
}
