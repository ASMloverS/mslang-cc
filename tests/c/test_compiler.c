#include "compiler/ms_compiler.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "object/ms_bigint.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "parser/ms_ast.h"
#include "parser/ms_parser.h"
#include "vm/ms_opcode.h"
#include "vm/ms_proto.h"
#include "vm/ms_state_internal.h"
#include "ms_test.h"

typedef struct {
  MsState state;
  struct MsDiagList diags;
  struct MsAstArena arena;
  struct MsLexer lexer;
  struct MsParser parser;
  struct MsCompiler compiler;
  struct MsAst* root;
  struct MsProto* proto;
  MsResult result;
} MsTestFixture;

static void msTestCompileWithFailAfter(MsTestFixture* fix, const char* source,
    uint32_t flags, int64_t failAfter) {
  memset(fix, 0, sizeof(*fix));
  msMemResetStats();
  msGcInit(&fix->state.gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(&fix->state, &fix->state.heap));
  MS_ASSERT_EQ(MS_OK, msDiagListInit(&fix->diags, "test.ms"));
  msAstArenaInit(&fix->arena);
  msLexerInit(&fix->lexer, source, strlen(source), "test.ms", &fix->diags);
  msParserInit(&fix->parser, &fix->lexer, &fix->arena, &fix->diags);
  msCompilerInit(&fix->compiler, &fix->state.heap, &fix->diags, "test.ms", flags);
  fix->result = msParserParse(&fix->parser, &fix->root);
  msLexerDestroy(&fix->lexer);
  if (fix->result == MS_OK) {
    msMemSetFailAfter(failAfter);
    fix->result = msCompilerCompile(&fix->compiler, fix->root, &fix->proto);
    msMemSetFailAfter(-1);
  }
}

static void msTestCompile(MsTestFixture* fix, const char* source, uint32_t flags) {
  msTestCompileWithFailAfter(fix, source, flags, -1);
}

static void msTestFixtureDestroy(MsTestFixture* fix) {
  msMemSetFailAfter(-1);
  msCompilerDestroy(&fix->compiler);
  msProtoFree(fix->proto);
  msAstArenaDestroy(&fix->arena);
  msHeapDestroy(&fix->state.heap);
  msGcDestroy(&fix->state.gc);
  msDiagListDestroy(&fix->diags);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static void msTestAssertOps(const struct MsProto* proto, const MsOpCode* ops, size_t count) {
  MS_ASSERT_TRUE(proto != NULL);
  if (proto == NULL) {
    return;
  }
  MS_ASSERT_EQ((long long)count, proto->codeLen);
  if (count > 0) {
    MS_ASSERT_TRUE(proto->code != NULL);
    if (proto->code == NULL) {
      return;
    }
  }
  size_t codeLen = proto->codeLen > 0 ? (size_t)proto->codeLen : 0;
  size_t n = count < codeLen ? count : codeLen;
  for (size_t i = 0; i < n; ++i) {
    MS_ASSERT_EQ(ops[i], msOpDecodeOp(proto->code[i]));
  }
}

static const struct MsObject* msTestConstAt(const struct MsProto* proto, int index,
    MsObjTag expectedTag) {
  MS_ASSERT_TRUE(proto != NULL);
  if (proto == NULL) {
    return NULL;
  }
  MS_ASSERT_TRUE(proto->consts != NULL);
  if (proto->consts == NULL) {
    return NULL;
  }
  MS_ASSERT_TRUE(index >= 0 && index < proto->constsLen);
  if (index < 0 || index >= proto->constsLen) {
    return NULL;
  }
  const struct MsObject* value = proto->consts[index];
  MS_ASSERT_TRUE(value != NULL);
  if (value == NULL) {
    return NULL;
  }
  MsObjTag actualTag = msObjectTag(value);
  MS_ASSERT_EQ(expectedTag, actualTag);
  if (actualTag != expectedTag) {
    return NULL;
  }
  return value;
}

static uint32_t msTestCodeAt(const struct MsProto* proto, int index) {
  MS_ASSERT_TRUE(proto != NULL);
  if (proto == NULL) {
    return 0;
  }
  MS_ASSERT_TRUE(proto->code != NULL);
  if (proto->code == NULL) {
    return 0;
  }
  MS_ASSERT_TRUE(index >= 0 && index < proto->codeLen);
  if (index < 0 || index >= proto->codeLen) {
    return 0;
  }
  return proto->code[index];
}

static int msTestFindOp(const struct MsProto* proto, MsOpCode op, int start) {
  MS_ASSERT_TRUE(proto != NULL);
  if (proto == NULL) {
    return -1;
  }
  for (int pc = start; pc < proto->codeLen; ++pc) {
    if (msOpDecodeOp(msTestCodeAt(proto, pc)) == op) {
      return pc;
    }
  }
  return -1;
}

MS_TEST(compiler, fstringStaticBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := f\"a{x:08d}b\";", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_LOAD_GLOBAL, MS_OP_LOAD_CONST, MS_OP_FORMAT_VALUE,
    MS_OP_LOAD_CONST, MS_OP_BUILD_STRING, MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, MS_ARRAY_LEN(expected));
  MS_ASSERT_EQ(3, msOpDecodeBx(msTestCodeAt(fix.proto, 5)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(3, fix.proto->stackSize);
  }
  const struct MsString* prefix = (const struct MsString*)msTestConstAt(fix.proto, 0, MS_TYPE_STRING);
  const struct MsString* spec = (const struct MsString*)msTestConstAt(fix.proto, 2, MS_TYPE_STRING);
  const struct MsString* suffix = (const struct MsString*)msTestConstAt(fix.proto, 3, MS_TYPE_STRING);
  if (prefix != NULL && spec != NULL && suffix != NULL) {
    MS_ASSERT_TRUE(strcmp(msStringData(prefix), "a") == 0);
    MS_ASSERT_TRUE(strcmp(msStringData(spec), "08d") == 0);
    MS_ASSERT_TRUE(strcmp(msStringData(suffix), "b") == 0);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, fstringSingleTextSkipsJoin) {
  static const char* sources[] = {"values := f\"\";", "values := f\"text\";"};
  for (size_t i = 0; i < MS_ARRAY_LEN(sources); ++i) {
    MsTestFixture fix;
    msTestCompile(&fix, sources[i], MS_COMPILE_DEFAULT);
    MS_ASSERT_EQ(MS_OK, fix.result);
    MS_ASSERT_EQ(-1, msTestFindOp(fix.proto, MS_OP_FORMAT_VALUE, 0));
    MS_ASSERT_EQ(-1, msTestFindOp(fix.proto, MS_OP_BUILD_STRING, 0));
    const struct MsString* text = (const struct MsString*)msTestConstAt(fix.proto, 0, MS_TYPE_STRING);
    if (text != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(text), i == 0 ? "" : "text") == 0);
    }
    msTestFixtureDestroy(&fix);
  }
}

MS_TEST(compiler, fstringRejectsInvalidStaticSpec) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := f\"{x:zz}\";", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  if (msDiagListCount(&fix.diags) > 0) {
    const struct MsDiag* diag = msDiagListAt(&fix.diags, 0);
    MS_ASSERT_EQ(320, (long long)diag->code);
    MS_ASSERT_EQ(1, (long long)diag->line);
    MS_ASSERT_EQ(16, (long long)diag->column);
  }
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "values := f\"{x:\xe4\xb8\xad>3zz}\";", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  if (msDiagListCount(&fix.diags) > 0) {
    const struct MsDiag* diag = msDiagListAt(&fix.diags, 0);
    MS_ASSERT_EQ(320, (long long)diag->code);
    MS_ASSERT_EQ(21, (long long)diag->column);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, fstringNestedFormatBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := f\"{value:{width}d}\";", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_GLOBAL, MS_OP_LOAD_NIL, MS_OP_FORMAT_VALUE,
    MS_OP_LOAD_CONST, MS_OP_BUILD_STRING, MS_OP_FORMAT_VALUE,
    MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, MS_ARRAY_LEN(expected));
  MS_ASSERT_EQ(2, msOpDecodeBx(msTestCodeAt(fix.proto, 5)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(3, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, fstringNestedExpressionDiagnostic) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := f\"{value:{1 + }d}\";", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(msDiagListCount(&fix.diags) >= 2);
  if (msDiagListCount(&fix.diags) >= 2) {
    const struct MsDiag* summary = msDiagListAt(&fix.diags, msDiagListCount(&fix.diags) - 1);
    MS_ASSERT_EQ(322, (long long)summary->code);
    MS_ASSERT_EQ(1, (long long)summary->line);
    MS_ASSERT_TRUE(summary->column >= 16);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, fstringRejectsUnpairedNestedSlice) {
  MsTestFixture fix;
  memset(&fix, 0, sizeof(fix));
  msMemResetStats();
  msGcInit(&fix.state.gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(&fix.state, &fix.state.heap));
  MS_ASSERT_EQ(MS_OK, msDiagListInit(&fix.diags, "test.ms"));
  msAstArenaInit(&fix.arena);
  const char* source = "values := f\"{value:{width}d}\";";
  msLexerInit(&fix.lexer, source, strlen(source), "test.ms", &fix.diags);
  msParserInit(&fix.parser, &fix.lexer, &fix.arena, &fix.diags);
  msCompilerInit(&fix.compiler, &fix.state.heap, &fix.diags, "test.ms", MS_COMPILE_DEFAULT);
  fix.result = msParserParse(&fix.parser, &fix.root);
  msLexerDestroy(&fix.lexer);
  MS_ASSERT_EQ(MS_OK, fix.result);
  struct MsAst* fstring = fix.root->as.block.items[0]->as.decl.values.items[0];
  struct MsAst* part = fstring->as.fstring.parts.items[0];
  part->as.fstringExpr.fmt = "{width";
  part->as.fstringExpr.fmtLen = 6;
  fix.result = msCompilerCompile(&fix.compiler, fix.root, &fix.proto);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  if (msDiagListCount(&fix.diags) > 0) {
    MS_ASSERT_EQ(321, (long long)msDiagListAt(&fix.diags, 0)->code);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, listComprehensionBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := [x * x for x in xs]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_GET_ITER, MS_OP_STORE_LOCAL, MS_OP_BUILD_LIST,
    MS_OP_LOAD_LOCAL, MS_OP_LOAD_NIL, MS_OP_STORE_LOCAL, MS_OP_ITER_NEXT,
    MS_OP_STORE_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_MUL,
    MS_OP_APPEND, MS_OP_JUMP, MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, MS_ARRAY_LEN(expected));
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, 12)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, listComprehensionFilterBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := [x for x in xs if x > 0]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_GET_ITER, MS_OP_STORE_LOCAL, MS_OP_BUILD_LIST,
    MS_OP_LOAD_LOCAL, MS_OP_LOAD_NIL, MS_OP_STORE_LOCAL, MS_OP_ITER_NEXT,
    MS_OP_STORE_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_LOAD_CONST, MS_OP_GT,
    MS_OP_JUMP_IF_FALSE, MS_OP_LOAD_LOCAL, MS_OP_APPEND, MS_OP_JUMP,
    MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, MS_ARRAY_LEN(expected));
  uint32_t filter = msTestCodeAt(fix.proto, 12);
  MS_ASSERT_EQ(15, 12 + 1 + msOpDecodeSAx(filter));
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, 14)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, cascadingComprehensionBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := [x + y for x in xs for y in ys]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  int iterCount = 0;
  int nextCount = 0;
  for (int pc = 0; pc < fix.proto->codeLen; ++pc) {
    MsOpCode op = msOpDecodeOp(msTestCodeAt(fix.proto, pc));
    iterCount += op == MS_OP_GET_ITER;
    nextCount += op == MS_OP_ITER_NEXT;
  }
  MS_ASSERT_EQ(2, iterCount);
  MS_ASSERT_EQ(2, nextCount);
  int appendPc = msTestFindOp(fix.proto, MS_OP_APPEND, 0);
  MS_ASSERT_TRUE(appendPc >= 0);
  MS_ASSERT_EQ(3, msOpDecodeA(msTestCodeAt(fix.proto, appendPc)));
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "values := [x + y + z for x in xs for y in ys for z in zs]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  appendPc = msTestFindOp(fix.proto, MS_OP_APPEND, 0);
  MS_ASSERT_TRUE(appendPc >= 0);
  MS_ASSERT_EQ(4, msOpDecodeA(msTestCodeAt(fix.proto, appendPc)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(6, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, comprehensionUnpackReservesTemporarySlot) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := [first for first, second in pairs]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  int unpackPc = msTestFindOp(fix.proto, MS_OP_UNPACK, 0);
  MS_ASSERT_TRUE(unpackPc >= 0);
  uint32_t unpack = msTestCodeAt(fix.proto, unpackPc);
  MS_ASSERT_EQ(2, msOpDecodeA(unpack));
  MS_ASSERT_EQ(MS_UNPACK_NO_STAR, msOpDecodeBx(unpack));
  int appendPc = msTestFindOp(fix.proto, MS_OP_APPEND, unpackPc + 1);
  MS_ASSERT_TRUE(appendPc >= 0);
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, appendPc)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(5, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, comprehensionClosesCapturesFromCurrentLevel) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := [(lambda: x) for x in xs for y in ys]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  int closeCount = 0;
  for (int pc = 0; pc < fix.proto->codeLen; ++pc) {
    uint32_t instr = msTestCodeAt(fix.proto, pc);
    if (msOpDecodeOp(instr) == MS_OP_CLOSE_UPVALS) {
      ++closeCount;
      MS_ASSERT_EQ(1, msOpDecodeA(instr));
    }
  }
  MS_ASSERT_EQ(2, closeCount);
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "values := [(lambda: x + y) for x in xs for y in ys]\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const uint8_t expectedSlots[] = {2, 1, 1};
  int closeIndex = 0;
  for (int pc = 0; pc < fix.proto->codeLen; ++pc) {
    uint32_t instr = msTestCodeAt(fix.proto, pc);
    if (msOpDecodeOp(instr) == MS_OP_CLOSE_UPVALS) {
      MS_ASSERT_TRUE(closeIndex < (int)MS_ARRAY_LEN(expectedSlots));
      MS_ASSERT_EQ(expectedSlots[closeIndex], msOpDecodeA(instr));
      ++closeIndex;
    }
  }
  MS_ASSERT_EQ((int)MS_ARRAY_LEN(expectedSlots), closeIndex);
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, dictComprehensionBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := {key: value for key, value in source}\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(msTestFindOp(fix.proto, MS_OP_BUILD_DICT, 0) >= 0);
  int addPc = msTestFindOp(fix.proto, MS_OP_DICT_ADD, 0);
  MS_ASSERT_TRUE(addPc >= 2);
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, addPc)));
  MS_ASSERT_EQ(MS_OP_LOAD_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, addPc - 2)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, addPc - 2)));
  MS_ASSERT_EQ(MS_OP_LOAD_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, addPc - 1)));
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, addPc - 1)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, setComprehensionBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "values := {x for x in xs}\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(msTestFindOp(fix.proto, MS_OP_BUILD_SET, 0) >= 0);
  int addPc = msTestFindOp(fix.proto, MS_OP_SET_ADD, 0);
  MS_ASSERT_TRUE(addPc >= 0);
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, addPc)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, comprehensionRejectsAddDepthOverflow) {
  char source[4096];
  size_t used = (size_t)snprintf(source, sizeof(source), "values := [x");
  for (int i = 0; i < 255; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, " for x in xs");
  }
  snprintf(source + used, sizeof(source) - used, "]\n");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, emptyModule) {
  MsTestFixture fix;
  msTestCompile(&fix, "", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(0, (long long)msDiagListCount(&fix.diags));
  static const MsOpCode expected[] = {MS_OP_LOAD_NIL, MS_OP_RETURN};
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(0, fix.proto->paramCount);
    MS_ASSERT_EQ(0, fix.proto->localCount);
    MS_ASSERT_EQ(1, fix.proto->stackSize);
    MS_ASSERT_TRUE(fix.proto->name != NULL);
    if (fix.proto->name != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(fix.proto->name), "<main>") == 0);
    }
    MS_ASSERT_TRUE(fix.proto->sourceFile != NULL);
    if (fix.proto->sourceFile != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(fix.proto->sourceFile), "test.ms") == 0);
    }
    MS_ASSERT_TRUE(!fix.proto->isAsync && !fix.proto->hasVarArgs && !fix.proto->hasKwArgs);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, scalarLiteralsAndDedup) {
  MsTestFixture fix;
  msTestCompile(&fix, "1; 1; true; false; nil;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(1, fix.proto->constsLen);
    const struct MsObject* one = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
    if (one != NULL) {
      MS_ASSERT_EQ(1, msIntWordValue(one));
    }
    MS_ASSERT_EQ(1, fix.proto->localCount);
  }
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_STORE_LOCAL,
    MS_OP_LOAD_CONST, MS_OP_STORE_LOCAL,
    MS_OP_LOAD_TRUE, MS_OP_STORE_LOCAL,
    MS_OP_LOAD_FALSE, MS_OP_STORE_LOCAL,
    MS_OP_LOAD_NIL, MS_OP_STORE_LOCAL,
    MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  if (fix.proto != NULL && fix.proto->code != NULL) {
    for (int i = 1; i < 10 && i < fix.proto->codeLen; i += 2) {
      MS_ASSERT_EQ(0, msOpDecodeA(fix.proto->code[i]));
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, numericLiteralBasesAndUnderscores) {
  MsTestFixture fix;
  msTestCompile(&fix, "0xff; 0o17; 0b1010; 1_000; 1_2.5_0e+1;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(5, fix.proto->constsLen);
    const struct MsObject* hexadecimal = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
    if (hexadecimal != NULL) {
      MS_ASSERT_EQ(255, msIntWordValue(hexadecimal));
    }
    const struct MsObject* octal = msTestConstAt(fix.proto, 1, MS_TYPE_INT);
    if (octal != NULL) {
      MS_ASSERT_EQ(15, msIntWordValue(octal));
    }
    const struct MsObject* binary = msTestConstAt(fix.proto, 2, MS_TYPE_INT);
    if (binary != NULL) {
      MS_ASSERT_EQ(10, msIntWordValue(binary));
    }
    const struct MsObject* grouped = msTestConstAt(fix.proto, 3, MS_TYPE_INT);
    if (grouped != NULL) {
      MS_ASSERT_EQ(1000, msIntWordValue(grouped));
    }
    const struct MsObject* floating = msTestConstAt(fix.proto, 4, MS_TYPE_FLOAT);
    if (floating != NULL) {
      MS_ASSERT_TRUE(msFloatValue(floating) == 125.0);
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, stringLiteralDecoding) {
  MsTestFixture fix;
  msTestCompile(&fix, "\"a\\n\\u0041\"; `a\\n`;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(2, fix.proto->constsLen);
    const struct MsString* escaped =
        (const struct MsString*)msTestConstAt(fix.proto, 0, MS_TYPE_STRING);
    const struct MsString* raw =
        (const struct MsString*)msTestConstAt(fix.proto, 1, MS_TYPE_STRING);
    if (escaped != NULL) {
      MS_ASSERT_EQ(3, (long long)msStringByteLen(escaped));
      if (msStringByteLen(escaped) >= 3) {
        MS_ASSERT_TRUE(memcmp(msStringData(escaped), "a\nA", 3) == 0);
      }
    }
    if (raw != NULL) {
      MS_ASSERT_EQ(3, (long long)msStringByteLen(raw));
      if (msStringByteLen(raw) >= 3) {
        MS_ASSERT_TRUE(memcmp(msStringData(raw), "a\\n", 3) == 0);
      }
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, bigIntegerLiteralCompiles) {
  MsTestFixture fix;
  msTestCompile(&fix, "9223372036854775808;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  MS_ASSERT_EQ(0, (long long)msDiagListCount(&fix.diags));
  if (fix.proto != NULL) {
    const struct MsObject* value = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
    MS_ASSERT_TRUE(value != NULL && msIntIsBig(value));
    if (value != NULL) {
      int comparison = 0;
      MS_ASSERT_TRUE(msIntCompareDouble(value, 9223372036854775808.0, &comparison));
      MS_ASSERT_EQ(0, comparison);
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, moduleDeclarationUsesGlobal) {
  MsTestFixture fix;
  msTestCompile(&fix, "x := 1; x;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_STORE_GLOBAL, MS_OP_LOAD_GLOBAL,
    MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  MS_ASSERT_EQ(1, msOpDecodeBx(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(1, msOpDecodeBx(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 3)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, siblingBlocksReuseSlots) {
  MsTestFixture fix;
  msTestCompile(&fix, "x := 0; { x := 1; x; } { x := 2; x; } x;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, 5)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 7)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, 9)));
  MS_ASSERT_EQ(MS_OP_LOAD_GLOBAL, msOpDecodeOp(msTestCodeAt(fix.proto, 10)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(2, fix.proto->localCount);
  }
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "{ 1; } { x := 2; x; }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_LOAD_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 5)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, 5)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, longIdentifierResolvesByContent) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "{ abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN := 1; abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN; }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(MS_OP_LOAD_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 2)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, declarationRhsReadsOuterSlot) {
  MsTestFixture fix;
  msTestCompile(&fix, "{ x := 1; { x := x; } }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_STORE_LOCAL, MS_OP_LOAD_LOCAL,
    MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, 3)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, binaryOpcodeMapping) {
  static const struct {
    const char* source;
    MsOpCode op;
  } cases[] = {
    {"a + b;", MS_OP_ADD}, {"a - b;", MS_OP_SUB}, {"a * b;", MS_OP_MUL},
    {"a / b;", MS_OP_DIV}, {"a div b;", MS_OP_FLOORDIV}, {"a % b;", MS_OP_MOD},
    {"a ** b;", MS_OP_POW}, {"a << b;", MS_OP_SHL}, {"a >> b;", MS_OP_SHR},
    {"a & b;", MS_OP_BITAND}, {"a | b;", MS_OP_BITOR}, {"a ^ b;", MS_OP_BITXOR}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    MsTestFixture fix;
    msTestCompile(&fix, cases[i].source, MS_COMPILE_DEFAULT);
    MS_ASSERT_EQ(MS_OK, fix.result);
    MS_ASSERT_EQ(cases[i].op, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
    if (fix.proto != NULL) {
      MS_ASSERT_EQ(2, fix.proto->stackSize);
    }
    msTestFixtureDestroy(&fix);
  }
  MsTestFixture fix;
  msTestCompile(&fix, "-a; ~a; not a; +a;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_NEG, msOpDecodeOp(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(MS_OP_INVERT, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(MS_OP_NOT, msOpDecodeOp(msTestCodeAt(fix.proto, 7)));
  MS_ASSERT_EQ(MS_OP_ADD, msOpDecodeOp(msTestCodeAt(fix.proto, 10)));
  MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(fix.proto, 10)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, constantFoldWhitelist) {
  MsTestFixture fix;
  msTestCompile(&fix, "1 + 2 * 3; -5; ~0; not nil; 1 + 2.0;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->constsLen);
  }
  const struct MsObject* seven = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
  if (seven != NULL) {
    MS_ASSERT_EQ(7, msIntWordValue(seven));
  }
  const struct MsObject* minusFive = msTestConstAt(fix.proto, 1, MS_TYPE_INT);
  if (minusFive != NULL) {
    MS_ASSERT_EQ(-5, msIntWordValue(minusFive));
  }
  const struct MsObject* minusOne = msTestConstAt(fix.proto, 2, MS_TYPE_INT);
  if (minusOne != NULL) {
    MS_ASSERT_EQ(-1, msIntWordValue(minusOne));
  }
  const struct MsObject* three = msTestConstAt(fix.proto, 3, MS_TYPE_FLOAT);
  if (three != NULL) {
    MS_ASSERT_TRUE(msFloatValue(three) == 3.0);
  }
  MS_ASSERT_EQ(MS_OP_LOAD_CONST, msOpDecodeOp(msTestCodeAt(fix.proto, 0)));
  MS_ASSERT_EQ(MS_OP_LOAD_TRUE, msOpDecodeOp(msTestCodeAt(fix.proto, 6)));
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "+5; 5 - 8;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsObject* five = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
  if (five != NULL) {
    MS_ASSERT_EQ(5, msIntWordValue(five));
  }
  const struct MsObject* minusThree = msTestConstAt(fix.proto, 1, MS_TYPE_INT);
  if (minusThree != NULL) {
    MS_ASSERT_EQ(-3, msIntWordValue(minusThree));
  }
  MS_ASSERT_EQ(MS_OP_LOAD_CONST, msOpDecodeOp(msTestCodeAt(fix.proto, 0)));
  MS_ASSERT_EQ(MS_OP_LOAD_CONST, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, int64MinAndOverflowBehavior) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "-9223372036854775808; 9223372036854775807 + 1; -9223372036854775808 * -1;",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsObject* int64Min = msTestConstAt(fix.proto, 0, MS_TYPE_INT);
  if (int64Min != NULL) {
    MS_ASSERT_EQ(INT64_MIN, msIntWordValue(int64Min));
  }
  MS_ASSERT_EQ(MS_OP_ADD, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(MS_OP_MUL, msOpDecodeOp(msTestCodeAt(fix.proto, 8)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, nonWhitelistOperationsRemain) {
  MsTestFixture fix;
  msTestCompile(&fix, "\"a\" + \"b\"; 1 / 0;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_ADD, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(MS_OP_DIV, msOpDecodeOp(msTestCodeAt(fix.proto, 6)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, foldedSignedZeroRemainDistinct) {
  MsTestFixture fix;
  msTestCompile(&fix, "-0.0; 0.0; +(-0.0);", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(2, fix.proto->constsLen);
  }
  const struct MsObject* negativeZero = msTestConstAt(fix.proto, 0, MS_TYPE_FLOAT);
  if (negativeZero != NULL) {
    MS_ASSERT_TRUE(signbit(msFloatValue(negativeZero)));
  }
  const struct MsObject* positiveZero = msTestConstAt(fix.proto, 1, MS_TYPE_FLOAT);
  if (positiveZero != NULL) {
    MS_ASSERT_TRUE(!signbit(msFloatValue(positiveZero)));
  }
  MS_ASSERT_EQ(MS_OP_LOAD_CONST, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(msOpDecodeBx(msTestCodeAt(fix.proto, 2)),
      msOpDecodeBx(msTestCodeAt(fix.proto, 4)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, logicalShortCircuitShape) {
  MsTestFixture fix;
  msTestCompile(&fix, "a and b; a or b;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_JUMP_IF_FALSE, msOpDecodeOp(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(2, msOpDecodeSAx(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(MS_OP_JUMP_IF_TRUE, msOpDecodeOp(msTestCodeAt(fix.proto, 11)));
  MS_ASSERT_EQ(2, msOpDecodeSAx(msTestCodeAt(fix.proto, 11)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(2, fix.proto->localCount);
  }
  msTestFixtureDestroy(&fix);

  for (int64_t failAfter = 0; failAfter < 64; ++failAfter) {
    MsTestFixture injection;
    msTestCompileWithFailAfter(&injection, "f(); a and b;",
        MS_COMPILE_DEFAULT, failAfter);
    MS_ASSERT_TRUE(injection.result == MS_OK || injection.result == MS_ERROR_OOM);
    msTestFixtureDestroy(&injection);
  }
}

MS_TEST(compiler, constantConditionsSelectOneBranch) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "false and x; true or x; true and x; a if true else b; a if false else b;",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  if (fix.proto != NULL) {
    for (int i = 0; i < fix.proto->codeLen; ++i) {
      MsOpCode op = msOpDecodeOp(msTestCodeAt(fix.proto, i));
      MS_ASSERT_TRUE(op != MS_OP_JUMP && op != MS_OP_JUMP_IF_FALSE && op != MS_OP_JUMP_IF_TRUE);
    }
  }
  MS_ASSERT_EQ(MS_OP_LOAD_FALSE, msOpDecodeOp(msTestCodeAt(fix.proto, 0)));
  MS_ASSERT_EQ(MS_OP_LOAD_TRUE, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(MS_OP_LOAD_GLOBAL, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, conditionalExpressionJumps) {
  MsTestFixture fix;
  msTestCompile(&fix, "a if c else b;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_JUMP_IF_FALSE, MS_OP_LOAD_GLOBAL, MS_OP_JUMP,
    MS_OP_LOAD_GLOBAL, MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  MS_ASSERT_EQ(2, msOpDecodeSAx(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(1, msOpDecodeSAx(msTestCodeAt(fix.proto, 3)));
  msTestFixtureDestroy(&fix);

  for (int64_t failAfter = 0; failAfter < 64; ++failAfter) {
    MsTestFixture injection;
    msTestCompileWithFailAfter(&injection, "f(); nil; a if c else b;",
        MS_COMPILE_DEFAULT, failAfter);
    MS_ASSERT_TRUE(injection.result == MS_OK || injection.result == MS_ERROR_OOM);
    msTestFixtureDestroy(&injection);
  }
}

MS_TEST(compiler, comparisonExpansion) {
  static const struct {
    const char* source;
    MsOpCode op;
    bool negate;
  } cases[] = {
    {"a < b;", MS_OP_LT, false}, {"a <= b;", MS_OP_LE, false},
    {"a > b;", MS_OP_GT, false}, {"a >= b;", MS_OP_GE, false},
    {"a == b;", MS_OP_EQ, false}, {"a != b;", MS_OP_NE, false},
    {"a in b;", MS_OP_IN, false}, {"a not in b;", MS_OP_IN, true},
    {"a is b;", MS_OP_IS, false}, {"a is not b;", MS_OP_IS, true}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    MsTestFixture fix;
    msTestCompile(&fix, cases[i].source, MS_COMPILE_DEFAULT);
    MS_ASSERT_EQ(MS_OK, fix.result);
    MS_ASSERT_EQ(cases[i].op, msOpDecodeOp(msTestCodeAt(fix.proto, 2)));
    MS_ASSERT_EQ(cases[i].negate ? MS_OP_NOT : MS_OP_STORE_LOCAL,
        msOpDecodeOp(msTestCodeAt(fix.proto, 3)));
    if (cases[i].negate) {
      MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 4)));
    }
    msTestFixtureDestroy(&fix);
  }

  MsTestFixture chain;
  msTestCompile(&chain, "a < b < c;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, chain.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_GLOBAL, MS_OP_CMP_CHAIN, MS_OP_LOAD_GLOBAL,
    MS_OP_LT, MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(chain.proto, expected, sizeof(expected) / sizeof(expected[0]));
  uint32_t instruction = msTestCodeAt(chain.proto, 2);
  MS_ASSERT_EQ(MS_OP_LT, msOpDecodeA(instruction));
  MS_ASSERT_EQ(2, msOpDecodeBx(instruction));
  if (chain.proto != NULL) {
    MS_ASSERT_EQ(2, chain.proto->stackSize);
  }
  msTestFixtureDestroy(&chain);
}

MS_TEST(compiler, comparisonChainRejectsInvalidOp) {
  for (size_t invalidIndex = 0; invalidIndex < 2; ++invalidIndex) {
    MsTestFixture fix;
    memset(&fix, 0, sizeof(fix));
    msMemResetStats();
    msGcInit(&fix.state.gc);
    MS_ASSERT_EQ(MS_OK, msHeapInit(&fix.state, &fix.state.heap));
    MS_ASSERT_EQ(MS_OK, msDiagListInit(&fix.diags, "test.ms"));
    msAstArenaInit(&fix.arena);
    const char* source = "a < b < c;";
    msLexerInit(&fix.lexer, source, strlen(source), "test.ms", &fix.diags);
    msParserInit(&fix.parser, &fix.lexer, &fix.arena, &fix.diags);
    msCompilerInit(&fix.compiler, &fix.state.heap, &fix.diags, "test.ms", MS_COMPILE_DEFAULT);
    fix.result = msParserParse(&fix.parser, &fix.root);
    msLexerDestroy(&fix.lexer);
    MS_ASSERT_EQ(MS_OK, fix.result);
    struct MsAst* comparison = fix.root->as.block.items[0]->as.exprStmt.expr;
    MS_ASSERT_EQ(MS_AST_COMPARE_CHAIN, comparison->kind);
    comparison->as.compareChain.ops[invalidIndex] = (MsCompareOp)-1;
    fix.result = msCompilerCompile(&fix.compiler, fix.root, &fix.proto);
    MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
    MS_ASSERT_TRUE(fix.proto == NULL);
    MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
    const struct MsDiag* diag = NULL;
    if (msDiagListCount(&fix.diags) > 0) {
      diag = msDiagListAt(&fix.diags, 0);
    }
    MS_ASSERT_TRUE(diag != NULL);
    if (diag != NULL) {
      MS_ASSERT_EQ(307, (long long)diag->code);
    }
    msTestFixtureDestroy(&fix);
  }
}

MS_TEST(compiler, positionalCallShape) {
  MsTestFixture fix;
  msTestCompile(&fix, "f(a, 1);", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_CALL, msOpDecodeOp(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(fix.proto, 3)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(3, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, functionProtoMetadata) {
  MsTestFixture fix;
  msTestCompile(&fix, "func add(a, b) { return a + b }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_MAKE_FUNCTION, msOpDecodeOp(msTestCodeAt(fix.proto, 0)));
  MS_ASSERT_EQ(MS_OP_STORE_GLOBAL, msOpDecodeOp(msTestCodeAt(fix.proto, 1)));
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(child != NULL);
  if (child != NULL) {
    MS_ASSERT_EQ(2, child->paramCount);
    MS_ASSERT_EQ(2, child->localCount);
    MS_ASSERT_EQ(2, child->stackSize);
    MS_ASSERT_TRUE(child->name != NULL);
    if (child->name != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(child->name), "add") == 0);
    }
    MS_ASSERT_TRUE(child->sourceFile != NULL);
    if (child->sourceFile != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(child->sourceFile), "test.ms") == 0);
    }
    static const MsOpCode expected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_ADD, MS_OP_RETURN
    };
    msTestAssertOps(child, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(child, 0)));
    MS_ASSERT_EQ(1, msOpDecodeA(msTestCodeAt(child, 1)));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, withBasicBytecode) {
  MsTestFixture fix;
  msTestCompile(&fix, "func run(manager) { with manager as value { pass } }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(child != NULL);
  if (child != NULL) {
    static const MsOpCode expected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_STORE_LOCAL,
      MS_OP_LOAD_LOCAL, MS_OP_GET_ATTR, MS_OP_STORE_LOCAL,
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_METHOD, MS_OP_CALL_METHOD, MS_OP_STORE_LOCAL,
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL,
      MS_OP_CALL, MS_OP_POP, MS_OP_JUMP,
      MS_OP_LOAD_LOCAL, MS_OP_EXC_INFO, MS_OP_CALL, MS_OP_JUMP_IF_TRUE, MS_OP_RERAISE,
      MS_OP_LOAD_NIL, MS_OP_RETURN
    };
    msTestAssertOps(child, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(6, child->localCount);
    MS_ASSERT_EQ(4, child->stackSize);
    MS_ASSERT_EQ(2, child->tryBlocksLen);
    if (child->tryBlocksLen == 2) {
      const struct MsTryBlock* guard = &child->tryBlocks[0];
      const struct MsTryBlock* body = &child->tryBlocks[1];
      MS_ASSERT_EQ(16, (long long)guard->pcStart);
      MS_ASSERT_EQ(21, (long long)guard->pcEnd);
      MS_ASSERT_EQ(MS_PROTO_PC_NONE, (long long)guard->handlerPc);
      MS_ASSERT_EQ(MS_PROTO_PC_NONE, (long long)guard->finallyPc);
      MS_ASSERT_EQ(3, guard->excSlot);
      MS_ASSERT_EQ(9, (long long)body->pcStart);
      MS_ASSERT_EQ(9, (long long)body->pcEnd);
      MS_ASSERT_EQ(16, (long long)body->handlerPc);
      MS_ASSERT_EQ(MS_PROTO_PC_NONE, (long long)body->finallyPc);
      MS_ASSERT_EQ(3, body->excSlot);
    }
  }
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "with manager { pass }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(msTestFindOp(fix.proto, MS_OP_POP, 0) >= 0);
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "func bad(manager) { value := nil; with manager as value { pass } }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "value := nil; with manager as value { pass }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, lambdaAndImplicitReturn) {
  MsTestFixture fix;
  msTestCompile(&fix, "lambda x: x; func f() { pass }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* lambda = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  const struct MsProto* function = fix.proto != NULL ? msProtoConstProto(fix.proto, 1) : NULL;
  MS_ASSERT_TRUE(lambda != NULL && function != NULL);
  if (lambda != NULL) {
    MS_ASSERT_TRUE(lambda->name != NULL);
    if (lambda->name != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(lambda->name), "<lambda>") == 0);
    }
    MS_ASSERT_TRUE(lambda->sourceFile != NULL);
    if (lambda->sourceFile != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(lambda->sourceFile), "test.ms") == 0);
    }
    MS_ASSERT_EQ(1, lambda->paramCount);
    MS_ASSERT_EQ(1, lambda->localCount);
    static const MsOpCode expected[] = {MS_OP_LOAD_LOCAL, MS_OP_RETURN};
    msTestAssertOps(lambda, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(lambda, 0)));
  }
  MS_ASSERT_EQ(MS_OP_MAKE_LAMBDA, msOpDecodeOp(msTestCodeAt(fix.proto, 0)));
  if (function != NULL) {
    MS_ASSERT_EQ(MS_OP_LOAD_NIL, msOpDecodeOp(msTestCodeAt(function, 0)));
    MS_ASSERT_EQ(MS_OP_RETURN, msOpDecodeOp(msTestCodeAt(function, 1)));
    MS_ASSERT_EQ(1, function->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, withReturnUsesCleanupCall) {
  MsTestFixture fix;
  msTestCompile(&fix, "func run(manager) { with manager { return manager() } }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(child != NULL);
  if (child != NULL) {
    MS_ASSERT_TRUE(msTestFindOp(child, MS_OP_CALL, 0) >= 0);
    MS_ASSERT_TRUE(msTestFindOp(child, MS_OP_TAIL_CALL, 0) < 0);
    int returnPc = msTestFindOp(child, MS_OP_RETURN, 0);
    int exitCall = -1;
    for (int pc = 0; pc < returnPc; ++pc) {
      if (msOpDecodeOp(msTestCodeAt(child, pc)) == MS_OP_CALL
          && msOpDecodeA(msTestCodeAt(child, pc)) == 3) {
        exitCall = pc;
      }
    }
    MS_ASSERT_TRUE(exitCall >= 0);
    if (exitCall >= 0) {
      MS_ASSERT_EQ(MS_OP_LOAD_NIL, msOpDecodeOp(msTestCodeAt(child, exitCall - 1)));
      MS_ASSERT_EQ(MS_OP_LOAD_NIL, msOpDecodeOp(msTestCodeAt(child, exitCall - 2)));
      MS_ASSERT_EQ(MS_OP_LOAD_NIL, msOpDecodeOp(msTestCodeAt(child, exitCall - 3)));
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, returnForms) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "func zero() { return; } func one() { return 7; } func pair() { return 3, 4; }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* zero = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  const struct MsProto* one = fix.proto != NULL ? msProtoConstProto(fix.proto, 2) : NULL;
  const struct MsProto* pair = fix.proto != NULL ? msProtoConstProto(fix.proto, 4) : NULL;
  MS_ASSERT_TRUE(zero != NULL && one != NULL && pair != NULL);
  if (zero != NULL) {
    static const MsOpCode expected[] = {MS_OP_LOAD_NIL, MS_OP_RETURN};
    msTestAssertOps(zero, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(1, zero->stackSize);
  }
  if (one != NULL) {
    static const MsOpCode expected[] = {MS_OP_LOAD_CONST, MS_OP_RETURN};
    msTestAssertOps(one, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(1, one->stackSize);
  }
  if (pair != NULL) {
    static const MsOpCode expected[] = {
      MS_OP_LOAD_CONST, MS_OP_LOAD_CONST, MS_OP_BUILD_LIST, MS_OP_RETURN
    };
    msTestAssertOps(pair, expected, sizeof(expected) / sizeof(expected[0]));
    MS_ASSERT_EQ(2, msOpDecodeA(msTestCodeAt(pair, 2)));
    MS_ASSERT_EQ(2, pair->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, tailCallShapes) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "func positional(target) { return target(1, 2); }"
      " func keyword(target, first, second) { return target(second = second, first = first); }"
      " func binary(target) { return target() + 1; }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* positional = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  const struct MsProto* keyword = fix.proto != NULL ? msProtoConstProto(fix.proto, 2) : NULL;
  const struct MsProto* binary = fix.proto != NULL ? msProtoConstProto(fix.proto, 4) : NULL;
  MS_ASSERT_TRUE(positional != NULL && keyword != NULL && binary != NULL);
  if (positional != NULL) {
    static const MsOpCode expected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_CONST, MS_OP_LOAD_CONST, MS_OP_TAIL_CALL, MS_OP_RETURN
    };
    msTestAssertOps(positional, expected, sizeof(expected) / sizeof(expected[0]));
    uint32_t call = msTestCodeAt(positional, 3);
    MS_ASSERT_EQ(2, msOpDecodeA(call));
    MS_ASSERT_EQ(0, msOpDecodeBx(call));
    MS_ASSERT_EQ(1, (long long)msProtoLineAt(positional, 3));
  }
  if (keyword != NULL) {
    static const MsOpCode expected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_TAIL_CALL, MS_OP_RETURN
    };
    msTestAssertOps(keyword, expected, sizeof(expected) / sizeof(expected[0]));
    uint32_t call = msTestCodeAt(keyword, 3);
    MS_ASSERT_EQ(0, msOpDecodeA(call));
    MS_ASSERT_EQ(1, msOpDecodeBx(call));
    MS_ASSERT_EQ(1, (long long)msProtoLineAt(keyword, 3));
    MS_ASSERT_EQ(1, keyword->constsLen);
    const struct MsList* names =
        (const struct MsList*)msTestConstAt(keyword, 0, MS_TYPE_LIST);
    MS_ASSERT_TRUE(names != NULL);
    if (names != NULL) {
      MS_ASSERT_EQ(2, msListLen(names));
    }
  }
  if (binary != NULL) {
    static const MsOpCode expected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_CALL, MS_OP_LOAD_CONST, MS_OP_ADD, MS_OP_RETURN
    };
    msTestAssertOps(binary, expected, sizeof(expected) / sizeof(expected[0]));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, tailKeywordCallUsesPlusOneAfterDedup) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "func repeat(target, first) { target(first = first); return target(first = first); }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(child != NULL);
  int ordinaryCall = -1;
  int tailCall = -1;
  if (child != NULL) {
    MS_ASSERT_EQ(1, child->constsLen);
    msTestConstAt(child, 0, MS_TYPE_LIST);
    for (int pc = 0; pc < child->codeLen; ++pc) {
      MsOpCode op = msOpDecodeOp(msTestCodeAt(child, pc));
      if (op == MS_OP_CALL_KW) {
        ordinaryCall = pc;
      } else if (op == MS_OP_TAIL_CALL) {
        tailCall = pc;
      }
    }
  }
  MS_ASSERT_TRUE(ordinaryCall >= 0 && tailCall >= 0);
  if (ordinaryCall >= 0 && tailCall >= 0) {
    uint32_t ordinary = msTestCodeAt(child, ordinaryCall);
    uint32_t tail = msTestCodeAt(child, tailCall);
    MS_ASSERT_EQ(0, msOpDecodeBx(ordinary));
    MS_ASSERT_EQ(1, msOpDecodeBx(tail));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, nestedFunctionProtoTree) {
  MsTestFixture fix;
  msTestCompile(&fix, "func outer() { func inner() { return 1; } }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* outer = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(outer != NULL);
  const struct MsProto* inner = outer != NULL ? msProtoConstProto(outer, 0) : NULL;
  MS_ASSERT_TRUE(inner != NULL);
  if (inner != NULL) {
    MS_ASSERT_TRUE(inner->name != NULL);
    if (inner->name != NULL) {
      MS_ASSERT_TRUE(strcmp(msStringData(inner->name), "inner") == 0);
    }
  }
  if (outer != NULL) {
    MS_ASSERT_EQ(MS_OP_MAKE_FUNCTION, msOpDecodeOp(msTestCodeAt(outer, 0)));
    MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(outer, 1)));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, asyncFlagIsPreserved) {
  MsTestFixture fix;
  msTestCompile(&fix, "async func f() { pass }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(child != NULL && child->isAsync);
  if (child != NULL) {
    MS_ASSERT_TRUE(!child->hasVarArgs && !child->hasKwArgs);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, defaultAndVariadicParamMetadata) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "func ordered(first = 1, second = 2) { return second; }"
      " func combined(first, second = 2, *rest, **options) { return first, second, rest, options; }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_LOAD_CONST, MS_OP_MAKE_FUNCTION, MS_OP_STORE_GLOBAL,
    MS_OP_LOAD_CONST, MS_OP_MAKE_FUNCTION, MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  MS_ASSERT_EQ(1, msOpDecodeBx(msTestCodeAt(fix.proto, 0)));
  MS_ASSERT_EQ(2, msOpDecodeBx(msTestCodeAt(fix.proto, 1)));
  MS_ASSERT_EQ(0, msOpDecodeBx(msTestCodeAt(fix.proto, 2)));
  MS_ASSERT_EQ(2, msOpDecodeBx(msTestCodeAt(fix.proto, 4)));
  MS_ASSERT_EQ(4, msOpDecodeBx(msTestCodeAt(fix.proto, 5)));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(2, fix.proto->stackSize);
    const struct MsObject* secondDefault = msTestConstAt(fix.proto, 2, MS_TYPE_INT);
    if (secondDefault != NULL) {
      MS_ASSERT_EQ(2, msIntWordValue(secondDefault));
    }
  }
  const struct MsProto* ordered = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(ordered != NULL);
  if (ordered != NULL) {
    MS_ASSERT_EQ(2, ordered->defaultCount);
  }
  const struct MsProto* child = fix.proto != NULL ? msProtoConstProto(fix.proto, 4) : NULL;
  MS_ASSERT_TRUE(child != NULL);
  if (child != NULL) {
    MS_ASSERT_EQ(2, child->paramCount);
    MS_ASSERT_EQ(1, child->defaultCount);
    MS_ASSERT_EQ(4, child->localCount);
    MS_ASSERT_EQ(4, child->stackSize);
    MS_ASSERT_TRUE(child->hasVarArgs);
    MS_ASSERT_TRUE(child->hasKwArgs);
    MS_ASSERT_TRUE(child->paramNames != NULL);
    if (child->paramNames != NULL) {
      MS_ASSERT_EQ(0, strcmp(msStringData(child->paramNames[0]), "first"));
      MS_ASSERT_EQ(0, strcmp(msStringData(child->paramNames[1]), "second"));
    }
    static const MsOpCode childExpected[] = {
      MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL, MS_OP_LOAD_LOCAL,
      MS_OP_BUILD_LIST, MS_OP_RETURN
    };
    msTestAssertOps(child, childExpected, sizeof(childExpected) / sizeof(childExpected[0]));
    for (int i = 0; i < 4; ++i) {
      MS_ASSERT_EQ(i, msOpDecodeA(msTestCodeAt(child, i)));
    }
    MS_ASSERT_EQ(4, msOpDecodeA(msTestCodeAt(child, 4)));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, requiredParamAfterDefaultIsRejected) {
  MsTestFixture fix;
  memset(&fix, 0, sizeof(fix));
  msMemResetStats();
  msGcInit(&fix.state.gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(&fix.state, &fix.state.heap));
  MS_ASSERT_EQ(MS_OK, msDiagListInit(&fix.diags, "test.ms"));
  msAstArenaInit(&fix.arena);
  const char* source = "func invalid(first = 1, second = 2) { pass }";
  msLexerInit(&fix.lexer, source, strlen(source), "test.ms", &fix.diags);
  msParserInit(&fix.parser, &fix.lexer, &fix.arena, &fix.diags);
  msCompilerInit(&fix.compiler, &fix.state.heap, &fix.diags, "test.ms", MS_COMPILE_DEFAULT);
  fix.result = msParserParse(&fix.parser, &fix.root);
  msLexerDestroy(&fix.lexer);
  MS_ASSERT_EQ(MS_OK, fix.result);
  struct MsAst* function = fix.root->as.block.items[0];
  function->as.func.params.items[1]->as.param.defaultValue = NULL;
  fix.result = msCompilerCompile(&fix.compiler, fix.root, &fix.proto);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(313, (long long)diag->code);
    MS_ASSERT_TRUE(strstr(diag->message, "non-default parameter follows default parameter") != NULL);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, outerLocalCompilesUpvalue) {
  MsTestFixture fix;
  msTestCompile(&fix, "func outer() { x := 1; func inner() { return x; } }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* outer = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  const struct MsProto* inner = outer != NULL ? msProtoConstProto(outer, 1) : NULL;
  MS_ASSERT_TRUE(inner != NULL);
  if (inner != NULL) {
    MS_ASSERT_EQ(1, inner->upvalueCount);
    MS_ASSERT_TRUE(inner->upvalueDescs != NULL);
    if (inner->upvalueDescs != NULL) {
      MS_ASSERT_EQ(1, inner->upvalueDescs[0].inStack);
      MS_ASSERT_EQ(0, inner->upvalueDescs[0].index);
    }
    static const MsOpCode expected[] = {MS_OP_LOAD_UPVAL, MS_OP_RETURN};
    msTestAssertOps(inner, expected, sizeof(expected) / sizeof(expected[0]));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, nestedOuterLocalForwardsUpvalue) {
  MsTestFixture fix;
  msTestCompile(&fix, "func outer() { x := 1; func middle() { func inner() { return x; } } }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* outer = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  const struct MsProto* middle = outer != NULL ? msProtoConstProto(outer, 1) : NULL;
  const struct MsProto* inner = middle != NULL ? msProtoConstProto(middle, 0) : NULL;
  MS_ASSERT_TRUE(middle != NULL && inner != NULL);
  if (middle != NULL && inner != NULL) {
    MS_ASSERT_EQ(1, middle->upvalueCount);
    MS_ASSERT_EQ(1, inner->upvalueCount);
    MS_ASSERT_TRUE(middle->upvalueDescs != NULL && inner->upvalueDescs != NULL);
    if (middle->upvalueDescs != NULL && inner->upvalueDescs != NULL) {
      MS_ASSERT_EQ(1, middle->upvalueDescs[0].inStack);
      MS_ASSERT_EQ(0, middle->upvalueDescs[0].index);
      MS_ASSERT_EQ(0, inner->upvalueDescs[0].inStack);
      MS_ASSERT_EQ(0, inner->upvalueDescs[0].index);
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, capturedBlockEmitsClose) {
  MsTestFixture fix;
  msTestCompile(&fix, "func outer() { if true { x := 1; func inner() { return x; } } }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* outer = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(outer != NULL);
  bool foundClose = false;
  if (outer != NULL) {
    for (int pc = 0; pc < outer->codeLen; ++pc) {
      uint32_t instr = msTestCodeAt(outer, pc);
      if (msOpDecodeOp(instr) == MS_OP_CLOSE_UPVALS) {
        foundClose = true;
        MS_ASSERT_EQ(0, msOpDecodeA(instr));
      }
    }
  }
  MS_ASSERT_TRUE(foundClose);
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "func outer() { if true { x := 1; func inner() { return 1; } } }",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  outer = fix.proto != NULL ? msProtoConstProto(fix.proto, 0) : NULL;
  MS_ASSERT_TRUE(outer != NULL);
  if (outer != NULL) {
    for (int pc = 0; pc < outer->codeLen; ++pc) {
      MS_ASSERT_TRUE(msOpDecodeOp(msTestCodeAt(outer, pc)) != MS_OP_CLOSE_UPVALS);
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, replPrintsOnlyLastExpression) {
  MsTestFixture fix;
  msTestCompile(&fix, "1; 2;", MS_COMPILE_REPL);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_CONST, MS_OP_STORE_LOCAL, MS_OP_LOAD_CONST,
    MS_OP_PRINT_EXPR, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  if (fix.proto != NULL && fix.proto->code != NULL) {
    for (int i = 0; i < fix.proto->codeLen; ++i) {
      if (i != 3) {
        MS_ASSERT_TRUE(msOpDecodeOp(fix.proto->code[i]) != MS_OP_PRINT_EXPR);
      }
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, assignmentUsesResolvedStore) {
  MsTestFixture fix;
  msTestCompile(&fix, "x := 0; x = 1; { y := 0; y = 2; }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_EQ(MS_OP_STORE_GLOBAL, msOpDecodeOp(msTestCodeAt(fix.proto, 3)));
  MS_ASSERT_EQ(MS_OP_STORE_LOCAL, msOpDecodeOp(msTestCodeAt(fix.proto, 7)));
  MS_ASSERT_EQ(0, msOpDecodeA(msTestCodeAt(fix.proto, 7)));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, indexReadAndWriteShapes) {
  MsTestFixture fix;
  msTestCompile(&fix, "xs[-1];", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode readExpected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_CONST, MS_OP_INDEX,
    MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, readExpected, sizeof(readExpected) / sizeof(readExpected[0]));
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "xs[i] = v;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode writeExpected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_GLOBAL, MS_OP_LOAD_GLOBAL,
    MS_OP_SET_INDEX, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, writeExpected, sizeof(writeExpected) / sizeof(writeExpected[0]));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, sliceReadWriteAndDeleteShapes) {
  MsTestFixture fix;
  msTestCompile(&fix, "xs[1::2];", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode readExpected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_CONST, MS_OP_LOAD_NIL, MS_OP_LOAD_CONST,
    MS_OP_SLICE, MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, readExpected, MS_ARRAY_LEN(readExpected));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "xs[:] = ys;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode writeExpected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_GLOBAL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL,
    MS_OP_LOAD_NIL, MS_OP_SET_SLICE, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, writeExpected, MS_ARRAY_LEN(writeExpected));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(5, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, "del xs[::-1];", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode deleteExpected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_NIL, MS_OP_LOAD_NIL, MS_OP_LOAD_CONST,
    MS_OP_DEL_SLICE, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, deleteExpected, MS_ARRAY_LEN(deleteExpected));
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, indexedAugAssignReusesHiddenLocals) {
  enum { statementCount = 90 };
  char source[statementCount * 14 + 1];
  size_t used = 0;
  for (int i = 0; i < statementCount; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "xs[0] += 1;");
  }
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(3, fix.proto->localCount);
    MS_ASSERT_EQ(3, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, unsupportedAugAssignTargetDiagnostic) {
  MsTestFixture fix;
  msTestCompile(&fix, "xs[:] += ys;", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  if (msDiagListCount(&fix.diags) > 0) {
    const struct MsDiag* diag = msDiagListAt(&fix.diags, 0);
    MS_ASSERT_TRUE(diag != NULL);
    if (diag != NULL) {
      MS_ASSERT_EQ(307, (long long)diag->code);
      MS_ASSERT_EQ(0, strcmp(diag->message, "unsupported augmented assignment target"));
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, lineTableFollowsStatements) {
  MsTestFixture fix;
  msTestCompile(&fix, "1;\n2;\n", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  MS_ASSERT_TRUE(fix.proto != NULL);
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(1, (long long)msProtoLineAt(fix.proto, 0));
    MS_ASSERT_EQ(2, (long long)msProtoLineAt(fix.proto, 2));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, unsupportedAndLimitDiagnostics) {
  static const struct {
    const char* source;
    uint32_t code;
    uint32_t column;
  } cases[] = {
    {"b\"x\";", 307, 1}
  };
  for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
    MsTestFixture fix;
    msTestCompile(&fix, cases[i].source, MS_COMPILE_DEFAULT);
    MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
    MS_ASSERT_TRUE(fix.proto == NULL);
    const struct MsDiag* diag = NULL;
    if (msDiagListCount(&fix.diags) > 0) {
      diag = msDiagListAt(&fix.diags, 0);
    }
    MS_ASSERT_TRUE(diag != NULL);
    if (diag != NULL) {
      MS_ASSERT_EQ((long long)cases[i].code, (long long)diag->code);
      MS_ASSERT_EQ(1, (long long)diag->line);
      MS_ASSERT_EQ((long long)cases[i].column, (long long)diag->column);
    }
    msTestFixtureDestroy(&fix);
  }
}

MS_TEST(compiler, keywordCallShape) {
  MsTestFixture fix;
  msTestCompile(&fix, "f(1, second = 2, third = 3);", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_GLOBAL, MS_OP_LOAD_CONST, MS_OP_LOAD_CONST, MS_OP_LOAD_CONST,
    MS_OP_CALL_KW, MS_OP_STORE_LOCAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  uint32_t call = msTestCodeAt(fix.proto, 4);
  MS_ASSERT_EQ(1, msOpDecodeA(call));
  int namesIndex = msOpDecodeBx(call);
  const struct MsList* names =
      (const struct MsList*)msTestConstAt(fix.proto, namesIndex, MS_TYPE_LIST);
  MS_ASSERT_TRUE(names != NULL);
  if (names != NULL) {
    MS_ASSERT_EQ(2, msListLen(names));
    if (msListLen(names) == 2) {
      MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(names->items[0]));
      MS_ASSERT_EQ(MS_TYPE_STRING, msObjectTag(names->items[1]));
      MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)names->items[0]), "second"));
      MS_ASSERT_EQ(0, strcmp(msStringData((struct MsString*)names->items[1]), "third"));
    }
  }
  if (fix.proto != NULL) {
    MS_ASSERT_EQ(4, fix.proto->stackSize);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, duplicateKeywordArgumentRejected) {
  MsTestFixture fix;
  msTestCompile(&fix, "add(first = 1, first = 2, second = 3);", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(307, (long long)diag->code);
    MS_ASSERT_TRUE(strstr(diag->message, "duplicate keyword argument 'first'") != NULL);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, keywordCallOomPathsHaveNoLeaks) {
  bool sawSuccess = false;
  for (int64_t failAfter = 0; failAfter < 128 && !sawSuccess; ++failAfter) {
    MsTestFixture fix;
    msTestCompileWithFailAfter(&fix, "f(1, second = 2, third = 3);",
        MS_COMPILE_DEFAULT, failAfter);
    if (fix.result == MS_OK) {
      sawSuccess = true;
    } else {
      MS_ASSERT_EQ(MS_ERROR_OOM, fix.result);
      MS_ASSERT_TRUE(fix.proto == NULL);
    }
    msTestFixtureDestroy(&fix);
  }
  MS_ASSERT_TRUE(sawSuccess);
}

MS_TEST(compiler, callArgumentLimit) {
  char source[2048];
  size_t used = 0;
  used += (size_t)snprintf(source + used, sizeof(source) - used, "f(");
  for (int i = 0; i < 256; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "%s0", i == 0 ? "" : ",");
  }
  snprintf(source + used, sizeof(source) - used, ");");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(312, (long long)diag->code);
    MS_ASSERT_EQ(1, (long long)diag->line);
    MS_ASSERT_EQ(2, (long long)diag->column);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, keywordArgumentsDoNotConsumePositionalLimit) {
  char source[4096];
  size_t used = 0;
  used += (size_t)snprintf(source + used, sizeof(source) - used, "f(");
  for (int i = 0; i < 256; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "%sk%d=0", i == 0 ? "" : ",", i);
  }
  snprintf(source + used, sizeof(source) - used, ");");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  if (fix.proto != NULL) {
    uint32_t call = msTestCodeAt(fix.proto, 257);
    MS_ASSERT_EQ(MS_OP_CALL_KW, msOpDecodeOp(call));
    MS_ASSERT_EQ(0, msOpDecodeA(call));
    const struct MsList* names =
        (const struct MsList*)msTestConstAt(fix.proto, msOpDecodeBx(call), MS_TYPE_LIST);
    if (names != NULL) {
      MS_ASSERT_EQ(256, msListLen(names));
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, keywordArgumentLimit) {
  char source[600000];
  size_t used = 0;
  used += (size_t)snprintf(source + used, sizeof(source) - used, "f(");
  for (int i = 0; i < 65536; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "%sk%d=0", i == 0 ? "" : ",", i);
  }
  snprintf(source + used, sizeof(source) - used, ");");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(312, (long long)diag->code);
    MS_ASSERT_EQ(0, strcmp(diag->message, "more than 65535 keyword arguments"));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, diagnosticCapStopsAtTwenty) {
  char source[160];
  size_t used = 0;
  for (int i = 0; i < MS_DIAG_MAX_COUNT; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "b\"\";");
  }
  used += (size_t)snprintf(source + used, sizeof(source) - used, "9223372036854775808;");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_EQ(MS_DIAG_MAX_COUNT, (long long)msDiagListCount(&fix.diags));
  for (int i = 0; i < MS_DIAG_MAX_COUNT; ++i) {
    const struct MsDiag* diag = msDiagListAt(&fix.diags, i);
    MS_ASSERT_TRUE(diag != NULL);
    if (diag != NULL) {
      MS_ASSERT_EQ(307, (long long)diag->code);
    }
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, constantFoldHonorsNodeDepth) {
  char source[4096];
  size_t used = 0;
  for (int i = 0; i < 520; ++i) {
    used += (size_t)snprintf(source + used, sizeof(source) - used, "not ");
  }
  snprintf(source + used, sizeof(source) - used, "nil;");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(311, (long long)diag->code);
    MS_ASSERT_EQ(1, (long long)diag->line);
    MS_ASSERT_EQ(2041, (long long)diag->column);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, tailCallHonorsNodeDepth) {
  char argument[4096];
  size_t used = 0;
  for (int i = 0; i < 508; ++i) {
    used += (size_t)snprintf(argument + used, sizeof(argument) - used, "not ");
  }
  snprintf(argument + used, sizeof(argument) - used, "nil");
  char ordinary[8192];
  char tail[8192];
  snprintf(ordinary, sizeof(ordinary), "func ordinary(target) { target(%s); }", argument);
  snprintf(tail, sizeof(tail), "func tail(target) { return target(%s); }", argument);

  MsTestFixture fix;
  msTestCompile(&fix, ordinary, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_EQ(311, (long long)msDiagListAt(&fix.diags, 0)->code);
  msTestFixtureDestroy(&fix);

  msTestCompile(&fix, tail, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  if (msDiagListCount(&fix.diags) > 0) {
    MS_ASSERT_EQ(311, (long long)msDiagListAt(&fix.diags, 0)->code);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, localAndScopeLimits) {
  char locals[8192];
  size_t used = 0;
  used += (size_t)snprintf(locals + used, sizeof(locals) - used, "{");
  for (int i = 0; i < 257; ++i) {
    used += (size_t)snprintf(locals + used, sizeof(locals) - used, "a%d := 0;", i);
  }
  snprintf(locals + used, sizeof(locals) - used, "}");
  MsTestFixture fix;
  msTestCompile(&fix, locals, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  const struct MsDiag* diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(306, (long long)diag->code);
  }
  msTestFixtureDestroy(&fix);

  char blocks[512];
  used = 0;
  for (int i = 0; i < 130; ++i) {
    used += (size_t)snprintf(blocks + used, sizeof(blocks) - used, "{");
  }
  used += (size_t)snprintf(blocks + used, sizeof(blocks) - used, "pass;");
  for (int i = 0; i < 130; ++i) {
    used += (size_t)snprintf(blocks + used, sizeof(blocks) - used, "}");
  }
  msTestCompile(&fix, blocks, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  diag = NULL;
  if (msDiagListCount(&fix.diags) > 0) {
    diag = msDiagListAt(&fix.diags, 0);
  }
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(306, (long long)diag->code);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, tailKeywordNameTableEncodingLimitReportsE309) {
  static const char statement[] = "    lambda: nil;\n";
  static char source[65535 * (sizeof(statement) - 1) + 128];
  size_t used = (size_t)snprintf(source, sizeof(source), "func f(target) {\n");
  for (int i = 0; i < 65535; ++i) {
    memcpy(source + used, statement, sizeof(statement) - 1);
    used += sizeof(statement) - 1;
  }
  used += (size_t)snprintf(source + used, sizeof(source) - used,
      "    return target(value = nil);\n}\n");
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  const struct MsDiag* diag = msDiagListCount(&fix.diags) > 0 ? msDiagListAt(&fix.diags, 0) : NULL;
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(309, (long long)diag->code);
    MS_ASSERT_EQ(65537, (long long)diag->line);
    MS_ASSERT_EQ(18, (long long)diag->column);
    MS_ASSERT_EQ(0, strcmp(diag->message, "proto size limit exceeded for tail keyword call"));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, protoConstLimitReportsE309) {
  static const char statement[] = "lambda: nil;\n";
  static char source[65537 * (sizeof(statement) - 1) + 1];
  size_t used = 0;
  for (int i = 0; i < 65537; ++i) {
    memcpy(source + used, statement, sizeof(statement) - 1);
    used += sizeof(statement) - 1;
  }
  source[used] = '\0';
  MsTestFixture fix;
  msTestCompile(&fix, source, MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, fix.result);
  MS_ASSERT_TRUE(fix.proto == NULL);
  MS_ASSERT_EQ(1, (long long)msDiagListCount(&fix.diags));
  const struct MsDiag* diag = msDiagListAt(&fix.diags, 0);
  MS_ASSERT_TRUE(diag != NULL);
  if (diag != NULL) {
    MS_ASSERT_EQ(309, (long long)diag->code);
    MS_ASSERT_EQ(65537, (long long)diag->line);
    MS_ASSERT_EQ(1, (long long)diag->column);
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, nestedProtoOomPathsHaveNoLeaks) {
  const char* source =
      "0 < 1 < 2 < 3 < 4 < 5 < 6 < 7 < 8 < 9 < 10; "
      "0 < 1 is not 2 is not 3 is not 4 is not 5 is not 6 is not 7 is not 8 is not 9 is not 10 is not 11; "
      "while true { while true { while true { "
      "while true { while true { while true { "
      "while true { while true { while true { "
      "for index := 0; index < 1; index++ { "
      "if true { break; } if true { break; } if true { break; } "
      "if true { break; } if true { break; } if true { break; } "
      "if true { break; } if true { break; } if true { break; } "
      "if true { continue; } if true { continue; } if true { continue; } "
      "if true { continue; } if true { continue; } if true { continue; } "
      "if true { continue; } if true { continue; } if true { continue; } "
      "} } } } } } } } } } "
      "func outer(first, second = 2, third = 3) { "
      "func inner(a, b = 2, c = 3) { return a + b; while false { break; continue; } } "
      "return inner(first, second = second, third = third); }";
  bool sawSuccess = false;
  for (int64_t failAfter = 0; failAfter < 512 && !sawSuccess; ++failAfter) {
    MsTestFixture fix;
    msTestCompileWithFailAfter(&fix, source, MS_COMPILE_DEFAULT, failAfter);
    if (fix.result == MS_OK) {
      sawSuccess = true;
    } else {
      MS_ASSERT_EQ(MS_ERROR_OOM, fix.result);
      MS_ASSERT_TRUE(fix.proto == NULL);
    }
    msTestFixtureDestroy(&fix);
  }
  MS_ASSERT_TRUE(sawSuccess);

  const char* conflict = "func outer() { global callback; func callback() { pass; } }";
  for (int64_t failAfter = 0; failAfter < 16; ++failAfter) {
    MsTestFixture fix;
    msTestCompileWithFailAfter(&fix, conflict, MS_COMPILE_DEFAULT, failAfter);
    MS_ASSERT_EQ(MS_ERROR_OOM, fix.result);
    MS_ASSERT_TRUE(fix.proto == NULL);
    msTestFixtureDestroy(&fix);
  }
}

MS_TEST(compiler, controlFlowJumpLinesUseOwningNodes) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "if (c +\n"
      "1) {\n"
      "  nil;\n"
      "} else {\n"
      "  nil;\n"
      "}\n"
      "(a +\n"
      "1) if (c +\n"
      "1) else b;\n"
      "while (c +\n"
      "1) {\n"
      "  nil;\n"
      "}\n"
      "for {\n"
      "  nil;\n"
      "}\n"
      "for i := 0; (i < 1 +\n"
      "1); i++ {\n"
      "  nil;\n"
      "}\n"
      "0 <\n"
      "1 <\n"
      "2;\n"
      "0 <\n"
      "1 is not\n"
      "2 is not\n"
      "3;\n",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const uint32_t falseJumpLines[] = {1, 8, 10, 17, 24, 24, 24};
  static const uint32_t jumpLines[] = {1, 8, 10, 14, 17, 24};
  size_t falseJumpCount = 0;
  size_t jumpCount = 0;
  size_t directChainCount = 0;
  int directChainPc = -1;
  MS_ASSERT_TRUE(fix.proto != NULL && fix.proto->code != NULL);
  if (fix.proto != NULL && fix.proto->code != NULL) {
    for (int pc = 0; pc < fix.proto->codeLen; ++pc) {
      MsOpCode op = msOpDecodeOp(fix.proto->code[pc]);
      if (op == MS_OP_JUMP_IF_FALSE) {
        MS_ASSERT_TRUE(falseJumpCount < sizeof(falseJumpLines) / sizeof(falseJumpLines[0]));
        if (falseJumpCount < sizeof(falseJumpLines) / sizeof(falseJumpLines[0])) {
          MS_ASSERT_EQ((long long)falseJumpLines[falseJumpCount],
              (long long)msProtoLineAt(fix.proto, pc));
        }
        ++falseJumpCount;
      } else if (op == MS_OP_JUMP) {
        MS_ASSERT_TRUE(jumpCount < sizeof(jumpLines) / sizeof(jumpLines[0]));
        if (jumpCount < sizeof(jumpLines) / sizeof(jumpLines[0])) {
          MS_ASSERT_EQ((long long)jumpLines[jumpCount], (long long)msProtoLineAt(fix.proto, pc));
        }
        ++jumpCount;
      } else if (op == MS_OP_CMP_CHAIN) {
        MS_ASSERT_EQ(21, (long long)msProtoLineAt(fix.proto, pc));
        ++directChainCount;
        directChainPc = pc;
      }
    }
  }
  MS_ASSERT_EQ((long long)(sizeof(falseJumpLines) / sizeof(falseJumpLines[0])), (long long)falseJumpCount);
  MS_ASSERT_EQ((long long)(sizeof(jumpLines) / sizeof(jumpLines[0])), (long long)jumpCount);
  MS_ASSERT_EQ(1, (long long)directChainCount);
  MS_ASSERT_TRUE(fix.proto != NULL && directChainPc >= 0 && directChainPc + 2 < fix.proto->codeLen);
  if (fix.proto != NULL && directChainPc >= 0 && directChainPc + 2 < fix.proto->codeLen) {
    MS_ASSERT_EQ(MS_OP_LT, msOpDecodeOp(msTestCodeAt(fix.proto, directChainPc + 2)));
    MS_ASSERT_EQ(21, (long long)msProtoLineAt(fix.proto, directChainPc + 2));
  }
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, emptyClassShape) {
  MsTestFixture fix;
  msTestCompile(&fix, "class Empty { pass }", MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_NIL, MS_OP_LOAD_CONST, MS_OP_MAKE_CLASS, MS_OP_STORE_GLOBAL, MS_OP_LOAD_NIL, MS_OP_RETURN
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  uint32_t makeClass = msTestCodeAt(fix.proto, 2);
  MS_ASSERT_EQ(0, msOpDecodeA(makeClass));
  msTestConstAt(fix.proto, msOpDecodeBx(msTestCodeAt(fix.proto, 1)), MS_TYPE_INT);
  msTestConstAt(fix.proto, msOpDecodeBx(makeClass), MS_TYPE_STRING);
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, superCallShape) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "class A { func value(self) { return 1 } }\n"
      "class B < A { func value(self) { return super.value() } }\n",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  const struct MsProto* method = NULL;
  for (int i = 0; fix.proto != NULL && i < fix.proto->constsLen; ++i) {
    const struct MsProto* candidate = msProtoConstProto(fix.proto, i);
    if (candidate != NULL) {
      method = candidate;
    }
  }
  MS_ASSERT_TRUE(method != NULL);
  static const MsOpCode expected[] = {
    MS_OP_LOAD_LOCAL, MS_OP_LOAD_SUPER, MS_OP_CALL_METHOD, MS_OP_RETURN
  };
  msTestAssertOps(method, expected, sizeof(expected) / sizeof(expected[0]));
  msTestFixtureDestroy(&fix);
}

MS_TEST(compiler, importFormsAndBindings) {
  MsTestFixture fix;
  msTestCompile(&fix,
      "import \"strings\"\n"
      "import \"a/b\"\n"
      "import \"a/b\" as c\n"
      "from \"strings\" import toUpper, split\n",
      MS_COMPILE_DEFAULT);
  MS_ASSERT_EQ(MS_OK, fix.result);
  static const MsOpCode expected[] = {
    MS_OP_IMPORT, MS_OP_STORE_GLOBAL,
    MS_OP_IMPORT, MS_OP_STORE_GLOBAL,
    MS_OP_IMPORT, MS_OP_STORE_GLOBAL,
    MS_OP_IMPORT_FROM, MS_OP_STORE_GLOBAL, MS_OP_STORE_GLOBAL,
    MS_OP_LOAD_NIL, MS_OP_RETURN,
  };
  msTestAssertOps(fix.proto, expected, sizeof(expected) / sizeof(expected[0]));
  const struct MsObject* path = msTestConstAt(fix.proto, msOpDecodeA(msTestCodeAt(fix.proto, 0)), MS_TYPE_STRING);
  MS_ASSERT_TRUE(path != NULL && strcmp(msStringData((const struct MsString*)path), "strings") == 0);
  const struct MsObject* binding = msTestConstAt(fix.proto, msOpDecodeBx(msTestCodeAt(fix.proto, 3)), MS_TYPE_STRING);
  MS_ASSERT_TRUE(binding != NULL && strcmp(msStringData((const struct MsString*)binding), "b") == 0);
  binding = msTestConstAt(fix.proto, msOpDecodeBx(msTestCodeAt(fix.proto, 5)), MS_TYPE_STRING);
  MS_ASSERT_TRUE(binding != NULL && strcmp(msStringData((const struct MsString*)binding), "c") == 0);
  const struct MsObject* names = msTestConstAt(fix.proto, msOpDecodeBx(msTestCodeAt(fix.proto, 6)), MS_TYPE_LIST);
  MS_ASSERT_TRUE(names != NULL && ((const struct MsList*)names)->len == 2);
  if (names != NULL && ((const struct MsList*)names)->len == 2) {
    const struct MsList* list = (const struct MsList*)names;
    MS_ASSERT_TRUE(strcmp(msStringData((const struct MsString*)list->items[0]), "toUpper") == 0);
    MS_ASSERT_TRUE(strcmp(msStringData((const struct MsString*)list->items[1]), "split") == 0);
  }
  msTestFixtureDestroy(&fix);
}

static const MsTestCase msTestCases[] = {
  {"Compiler.FstringStaticBytecode", testcompilerfstringStaticBytecode},
  {"Compiler.FstringSingleTextSkipsJoin", testcompilerfstringSingleTextSkipsJoin},
  {"Compiler.FstringRejectsInvalidStaticSpec", testcompilerfstringRejectsInvalidStaticSpec},
  {"Compiler.FstringNestedFormatBytecode", testcompilerfstringNestedFormatBytecode},
  {"Compiler.FstringNestedExpressionDiagnostic", testcompilerfstringNestedExpressionDiagnostic},
  {"Compiler.FstringRejectsUnpairedNestedSlice", testcompilerfstringRejectsUnpairedNestedSlice},
  {"Compiler.ListComprehensionBytecode", testcompilerlistComprehensionBytecode},
  {"Compiler.ListComprehensionFilterBytecode", testcompilerlistComprehensionFilterBytecode},
  {"Compiler.CascadingComprehensionBytecode", testcompilercascadingComprehensionBytecode},
  {"Compiler.ComprehensionUnpackReservesTemporarySlot", testcompilercomprehensionUnpackReservesTemporarySlot},
  {"Compiler.ComprehensionClosesCapturesFromCurrentLevel", testcompilercomprehensionClosesCapturesFromCurrentLevel},
  {"Compiler.DictComprehensionBytecode", testcompilerdictComprehensionBytecode},
  {"Compiler.SetComprehensionBytecode", testcompilersetComprehensionBytecode},
  {"Compiler.ComprehensionRejectsAddDepthOverflow", testcompilercomprehensionRejectsAddDepthOverflow},
  {"Compiler.EmptyModule", testcompileremptyModule},
  {"Compiler.ImportFormsAndBindings", testcompilerimportFormsAndBindings},
  {"Compiler.EmptyClassShape", testcompileremptyClassShape},
  {"Compiler.SuperCallShape", testcompilersuperCallShape},
  {"Compiler.ScalarLiteralsAndDedup", testcompilerscalarLiteralsAndDedup},
  {"Compiler.NumericLiteralBasesAndUnderscores", testcompilernumericLiteralBasesAndUnderscores},
  {"Compiler.StringLiteralDecoding", testcompilerstringLiteralDecoding},
  {"Compiler.BigIntegerLiteralCompiles", testcompilerbigIntegerLiteralCompiles},
  {"Compiler.ModuleDeclarationUsesGlobal", testcompilermoduleDeclarationUsesGlobal},
  {"Compiler.SiblingBlocksReuseSlots", testcompilersiblingBlocksReuseSlots},
  {"Compiler.LongIdentifierResolvesByContent", testcompilerlongIdentifierResolvesByContent},
  {"Compiler.DeclarationRhsReadsOuterSlot", testcompilerdeclarationRhsReadsOuterSlot},
  {"Compiler.BinaryOpcodeMapping", testcompilerbinaryOpcodeMapping},
  {"Compiler.ConstantFoldWhitelist", testcompilerconstantFoldWhitelist},
  {"Compiler.Int64MinAndOverflowBehavior", testcompilerint64MinAndOverflowBehavior},
  {"Compiler.NonWhitelistOperationsRemain", testcompilernonWhitelistOperationsRemain},
  {"Compiler.FoldedSignedZeroRemainDistinct", testcompilerfoldedSignedZeroRemainDistinct},
  {"Compiler.LogicalShortCircuitShape", testcompilerlogicalShortCircuitShape},
  {"Compiler.ConstantConditionsSelectOneBranch", testcompilerconstantConditionsSelectOneBranch},
  {"Compiler.ConditionalExpressionJumps", testcompilerconditionalExpressionJumps},
  {"Compiler.ComparisonExpansion", testcompilercomparisonExpansion},
  {"Compiler.PositionalCallShape", testcompilerpositionalCallShape},
  {"Compiler.FunctionProtoMetadata", testcompilerfunctionProtoMetadata},
  {"Compiler.WithBasicBytecode", testcompilerwithBasicBytecode},
  {"Compiler.WithReturnUsesCleanupCall", testcompilerwithReturnUsesCleanupCall},
  {"Compiler.LambdaAndImplicitReturn", testcompilerlambdaAndImplicitReturn},
  {"Compiler.ReturnForms", testcompilerreturnForms},
  {"Compiler.TailCallShapes", testcompilertailCallShapes},
  {"Compiler.TailKeywordCallUsesPlusOneAfterDedup", testcompilertailKeywordCallUsesPlusOneAfterDedup},
  {"Compiler.NestedFunctionProtoTree", testcompilernestedFunctionProtoTree},
  {"Compiler.AsyncFlagIsPreserved", testcompilerasyncFlagIsPreserved},
  {"Compiler.DefaultAndVariadicParamMetadata", testcompilerdefaultAndVariadicParamMetadata},
  {"Compiler.RequiredParamAfterDefaultIsRejected", testcompilerrequiredParamAfterDefaultIsRejected},
  {"Compiler.OuterLocalCompilesUpvalue", testcompilerouterLocalCompilesUpvalue},
  {"Compiler.NestedOuterLocalForwardsUpvalue", testcompilernestedOuterLocalForwardsUpvalue},
  {"Compiler.CapturedBlockEmitsClose", testcompilercapturedBlockEmitsClose},
  {"Compiler.ReplPrintsOnlyLastExpression", testcompilerreplPrintsOnlyLastExpression},
  {"Compiler.AssignmentUsesResolvedStore", testcompilerassignmentUsesResolvedStore},
  {"Compiler.IndexReadAndWriteShapes", testcompilerindexReadAndWriteShapes},
  {"Compiler.SliceReadWriteAndDeleteShapes", testcompilersliceReadWriteAndDeleteShapes},
  {"Compiler.IndexedAugAssignReusesHiddenLocals", testcompilerindexedAugAssignReusesHiddenLocals},
  {"Compiler.UnsupportedAugAssignTargetDiagnostic", testcompilerunsupportedAugAssignTargetDiagnostic},
  {"Compiler.LineTableFollowsStatements", testcompilerlineTableFollowsStatements},
  {"Compiler.ControlFlowJumpLinesUseOwningNodes", testcompilercontrolFlowJumpLinesUseOwningNodes},
  {"Compiler.UnsupportedAndLimitDiagnostics", testcompilerunsupportedAndLimitDiagnostics},
  {"Compiler.KeywordCallShape", testcompilerkeywordCallShape},
  {"Compiler.DuplicateKeywordArgumentRejected", testcompilerduplicateKeywordArgumentRejected},
  {"Compiler.KeywordCallOomPathsHaveNoLeaks", testcompilerkeywordCallOomPathsHaveNoLeaks},
  {"Compiler.CallArgumentLimit", testcompilercallArgumentLimit},
  {"Compiler.KeywordArgumentsDoNotConsumePositionalLimit", testcompilerkeywordArgumentsDoNotConsumePositionalLimit},
  {"Compiler.KeywordArgumentLimit", testcompilerkeywordArgumentLimit},
  {"Compiler.DiagnosticCapStopsAtTwenty", testcompilerdiagnosticCapStopsAtTwenty},
  {"Compiler.ConstantFoldHonorsNodeDepth", testcompilerconstantFoldHonorsNodeDepth},
  {"Compiler.TailCallHonorsNodeDepth", testcompilertailCallHonorsNodeDepth},
  {"Compiler.LocalAndScopeLimits", testcompilerlocalAndScopeLimits},
  {"Compiler.TailKeywordNameTableEncodingLimitReportsE309",
    testcompilertailKeywordNameTableEncodingLimitReportsE309},
  {"Compiler.ProtoConstLimitReportsE309", testcompilerprotoConstLimitReportsE309},
  {"Compiler.NestedProtoOomPathsHaveNoLeaks", testcompilernestedProtoOomPathsHaveNoLeaks},
  {"Compiler.ComparisonChainRejectsInvalidOp", testcompilercomparisonChainRejectsInvalidOp},
};

MS_TEST_MAIN(msTestCases)
