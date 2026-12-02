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
#include "parser/ms_parser.h"
#include "vm/ms_opcode.h"

static void msFstringEmitSpec(struct MsCompiler* c, const struct MsAst* node, const struct MsAst* part,
    const char* spec, size_t specLen);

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

static void msFstringEmitJoin(struct MsCompiler* c, const struct MsAst* node, size_t count) {
  if (count == 0) {
    msFstringEmitString(c, node, "", 0, false);
  } else if (count > UINT16_MAX) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 309, "too many f-string segments");
  } else if (count > 1) {
    msCompilerEmitABC(c, MS_OP_BUILD_STRING, 0, (uint16_t)count, 1 - (int)count);
  }
}

static struct MsAst msFstringLocation(const struct MsAst* part, const char* at) {
  struct MsAst location = *part;
  if (part->as.fstringExpr.hasFmt && at >= part->as.fstringExpr.fmt) {
    location.line = part->as.fstringExpr.fmtLine;
    location.column = part->as.fstringExpr.fmtColumn + (uint32_t)(at - part->as.fstringExpr.fmt);
  }
  return location;
}

static void msFstringEmitFieldExpr(struct MsCompiler* c, const struct MsAst* node,
    const char* text, size_t textLen, const struct MsAst* location) {
  struct MsAstArena arena;
  msAstArenaInit(&arena);
  struct MsLexer lexer;
  msLexerInit(&lexer, text, textLen, c->sourceFile, c->diags);
  lexer.line = location->line;
  lexer.column = location->column;
  struct MsParser parser;
  msParserInit(&parser, &lexer, &arena, c->diags);
  struct MsAst* root = NULL;
  MsResult result = msParserParse(&parser, &root);
  msLexerDestroy(&lexer);
  bool valid = result == MS_OK && root != NULL && root->kind == MS_AST_SOURCE_FILE
      && root->as.block.count == 1 && root->as.block.items[0]->kind == MS_AST_EXPR_STMT;
  if (valid) {
    msCompilerCompileExpr(c, root->as.block.items[0]->as.exprStmt.expr);
  } else if (result == MS_ERROR_OOM) {
    msCompilerFail(c, location, MS_ERROR_OOM, 0, "out of memory");
  } else {
    msCompilerFail(c, location, MS_ERROR_SYNTAX, 322, "invalid nested f-string expression");
  }
  msAstArenaDestroy(&arena);
  msCompilerSetSourceNode(c, node);
}

static size_t msFstringSkipQuoted(const char* text, size_t textLen, size_t offset) {
  char quote = text[offset];
  size_t cursor = offset + 1;
  while (cursor < textLen) {
    if (text[cursor] == quote) {
      return cursor + 1;
    }
    if (quote == '"' && text[cursor] == '\\' && cursor + 1 < textLen) {
      cursor += 2;
    } else {
      ++cursor;
    }
  }
  return textLen;
}

static size_t msFstringFieldColon(const char* field, size_t fieldLen) {
  int depth = 0;
  for (size_t i = 0; i < fieldLen; ++i) {
    if (field[i] == '"' || field[i] == '`') {
      i = msFstringSkipQuoted(field, fieldLen, i) - 1;
    } else if (field[i] == '{' || field[i] == '[' || field[i] == '(') {
      ++depth;
    } else if (field[i] == '}' || field[i] == ']' || field[i] == ')') {
      --depth;
    } else if (field[i] == ':' && depth == 0) {
      return i;
    }
  }
  return fieldLen;
}

static void msFstringEmitNestedField(struct MsCompiler* c, const struct MsAst* node,
    const struct MsAst* part, const char* field, size_t fieldLen) {
  size_t colon = msFstringFieldColon(field, fieldLen);
  struct MsAst location = msFstringLocation(part, field);
  ++location.column;
  msFstringEmitFieldExpr(c, node, field, colon, &location);
  if (c->sticky != MS_OK) {
    return;
  }
  msCompilerSetSourceNode(c, node);
  if (colon == fieldLen) {
    msCompilerEmitABC(c, MS_OP_LOAD_NIL, 0, 0, 1);
  } else {
    const char* childSpec = field + colon + 1;
    msFstringEmitSpec(c, node, part, childSpec, fieldLen - colon - 1);
  }
  msCompilerEmitABC(c, MS_OP_FORMAT_VALUE, 0, 0, -1);
}

static void msFstringEmitLiteral(struct MsCompiler* c, const struct MsAst* node,
    const char* literal, size_t literalLen, size_t* count) {
  if (literalLen == 0 || c->sticky != MS_OK) {
    return;
  }
  msFstringEmitString(c, node, literal, literalLen, false);
  ++*count;
}

static void msFstringEmitDynamicSpec(struct MsCompiler* c, const struct MsAst* node,
    const struct MsAst* part, const char* spec, size_t specLen) {
  size_t count = 0;
  size_t literalStart = 0;
  size_t offset = 0;
  while (offset < specLen && c->sticky == MS_OK) {
    if ((spec[offset] == '{' && offset + 1 < specLen && spec[offset + 1] == '{')
        || (spec[offset] == '}' && offset + 1 < specLen && spec[offset + 1] == '}')) {
      msFstringEmitLiteral(c, node, spec + literalStart, offset - literalStart, &count);
      msFstringEmitString(c, node, spec + offset, 1, false);
      ++count;
      offset += 2;
      literalStart = offset;
      continue;
    }
    if (spec[offset] == '}') {
      struct MsAst location = msFstringLocation(part, spec + offset);
      msCompilerFail(c, &location, MS_ERROR_SYNTAX, 321, "unpaired '}' in nested format specification");
      break;
    }
    if (spec[offset] != '{') {
      ++offset;
      continue;
    }
    msFstringEmitLiteral(c, node, spec + literalStart, offset - literalStart, &count);
    size_t fieldStart = offset + 1;
    size_t cursor = fieldStart;
    int depth = 1;
    while (cursor < specLen && depth > 0) {
      if (spec[cursor] == '"' || spec[cursor] == '`') {
        cursor = msFstringSkipQuoted(spec, specLen, cursor);
        continue;
      }
      if (spec[cursor] == '{') {
        ++depth;
      } else if (spec[cursor] == '}') {
        --depth;
      }
      ++cursor;
    }
    if (depth != 0) {
      struct MsAst location = msFstringLocation(part, spec + offset);
      msCompilerFail(c, &location, MS_ERROR_SYNTAX, 321, "unpaired '{' in nested format specification");
      break;
    }
    msFstringEmitNestedField(c, node, part, spec + fieldStart, cursor - fieldStart - 1);
    ++count;
    offset = cursor;
    literalStart = offset;
  }
  msFstringEmitLiteral(c, node, spec + literalStart, specLen - literalStart, &count);
  if (c->sticky == MS_OK) {
    msCompilerSetSourceNode(c, node);
    msFstringEmitJoin(c, node, count);
  }
}

static void msFstringEmitSpec(struct MsCompiler* c, const struct MsAst* node, const struct MsAst* part,
    const char* spec, size_t specLen) {
  if (!msFstringHasNestedSyntax(spec, specLen)) {
    struct MsFormatSpec parsed;
    size_t errAt = 0;
    if (msFormatParsePySpec(spec, specLen, &parsed, &errAt) != MS_OK) {
      char message[MS_DIAG_MESSAGE_LEN];
      int shownLen = specLen > 80 ? 80 : (int)specLen;
      snprintf(message, sizeof(message), "invalid format specification '%.*s' at byte %zu", shownLen, spec, errAt);
      struct MsAst location = msFstringLocation(part, spec + errAt);
      msCompilerFail(c, &location, MS_ERROR_SYNTAX, 320, message);
      return;
    }
    msFstringEmitString(c, node, spec, specLen, false);
    return;
  }
  if (c->nodeDepth >= MS_COMPILER_MAX_NODE_DEPTH) {
    msCompilerFail(c, node, MS_ERROR_SYNTAX, 311, "AST nesting depth exceeded");
    return;
  }
  ++c->nodeDepth;
  msFstringEmitDynamicSpec(c, node, part, spec, specLen);
  --c->nodeDepth;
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
      msFstringEmitSpec(c, node, part, part->as.fstringExpr.fmt, part->as.fstringExpr.fmtLen);
    }
    msCompilerEmitABC(c, MS_OP_FORMAT_VALUE, 0, 0, -1);
    ++count;
  }
  if (c->sticky != MS_OK) {
    return c->sticky;
  }
  msCompilerSetSourceNode(c, node);
  msFstringEmitJoin(c, node, count);
  return c->sticky;
}
