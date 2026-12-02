#include "compiler/ms_fstring.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#include "compiler/ms_compiler.h"
#include "core/ms_diag.h"
#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "object/ms_format.h"
#include "object/ms_string.h"
#include "parser/ms_ast.h"
#include "vm/ms_opcode.h"

static void msFstringEmitString(struct MsCompiler* c, const struct MsAst* node,
    const char* text, size_t textLen, bool decode) {
  char* decoded = NULL;
  size_t decodedLen = 0;
  if (decode) {
    MsResult result = msLexerUnescapeFstringText(text, textLen, &decoded, &decodedLen);
    if (result != MS_OK) {
      msCompilerFail(c, node, result, result == MS_ERROR_OOM ? 0 : 320,
          result == MS_ERROR_OOM ? "out of memory" : "invalid f-string text");
      return;
    }
    text = decoded;
    textLen = decodedLen;
  }
  struct MsString* value = msStringNew(c->heap, text, textLen);
  msFree(decoded);
  if (value == NULL) {
    msCompilerFail(c, node, MS_ERROR_OOM, 0, "out of memory");
    return;
  }
  msCompilerEmitConstObject(c, (struct MsObject*)value);
}

static bool msFstringHasNestedSyntax(const char* spec, size_t specLen) {
  for (size_t i = 0; i < specLen; ++i) {
    if (spec[i] == '{' || spec[i] == '}') {
      return true;
    }
  }
  return false;
}

static void msFstringEmitStaticSpec(struct MsCompiler* c, const struct MsAst* node,
    const struct MsAst* part) {
  const char* spec = part->as.fstringExpr.fmt;
  size_t specLen = part->as.fstringExpr.fmtLen;
  if (msFstringHasNestedSyntax(spec, specLen)) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 320, "nested format fields are not implemented");
    return;
  }
  struct MsFormatSpec parsed;
  size_t errAt = 0;
  if (msFormatParsePySpec(spec, specLen, &parsed, &errAt) != MS_OK) {
    char message[MS_DIAG_MESSAGE_LEN];
    int shownLen = specLen > 80 ? 80 : (int)specLen;
    snprintf(message, sizeof(message), "invalid format specification '%.*s' at byte %zu", shownLen, spec, errAt);
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 320, message);
    return;
  }
  msFstringEmitString(c, node, spec, specLen, false);
}

MsResult msFstringCompile(struct MsCompiler* c, const struct MsAst* node) {
  if (c == NULL || node == NULL || node->kind != MS_AST_FSTRING) {
    return MS_ERROR_RUNTIME;
  }
  size_t count = 0;
  const struct MsAstList* parts = &node->as.fstring.parts;
  for (size_t i = 0; i < parts->count && c->sticky == MS_OK; ++i) {
    const struct MsAst* part = parts->items[i];
    msCompilerSetSourceNode(c, node);
    if (part->kind == MS_AST_FSTRING_TEXT) {
      if (part->as.literal.length > 0) {
        msFstringEmitString(c, node, part->as.literal.start, part->as.literal.length, true);
        ++count;
      }
      continue;
    }
    MS_ASSERT(part->kind == MS_AST_FSTRING_EXPR);
    msCompilerCompileExpr(c, part->as.fstringExpr.expr);
    msCompilerSetSourceNode(c, node);
    if (!part->as.fstringExpr.hasFmt) {
      msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
    } else {
      msFstringEmitStaticSpec(c, node, part);
    }
    msCompilerEmitABC(c, MS_OP_FORMAT_VALUE, 0, 0, -1);
    ++count;
  }
  if (c->sticky != MS_OK) {
    return c->sticky;
  }
  msCompilerSetSourceNode(c, node);
  if (count == 0) {
    msFstringEmitString(c, node, "", 0, false);
  } else if (count == 1) {
    return MS_OK;
  } else if (count > UINT16_MAX) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 309, "too many f-string segments");
  } else {
    msCompilerEmitABC(c, MS_OP_BUILD_STRING, 0, (uint16_t)count, 1 - (int)count);
  }
  return c->sticky;
}
