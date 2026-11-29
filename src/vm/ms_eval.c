#include "vm/ms_eval.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <mslang/state.h>

#include "compiler/ms_compiler.h"
#include "core/ms_diag.h"
#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "module/ms_module.h"
#include "parser/ms_ast.h"
#include "parser/ms_parser.h"
#include "platform/ms_path.h"
#include "vm/ms_proto.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"

static char* msEvalReadFile(MsState* L, const char* path, size_t* outLen) {
  *outLen = 0;
  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    int sysErrno = errno;
    msRaiseOSError(L, sysErrno, "%s", path);
    return NULL;
  }
  if (fseek(file, 0, SEEK_END) != 0) {
    int sysErrno = errno;
    fclose(file);
    msRaiseOSError(L, sysErrno, "%s", path);
    return NULL;
  }
  long size = ftell(file);
  if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
    int sysErrno = errno;
    fclose(file);
    msRaiseOSError(L, sysErrno, "%s", path);
    return NULL;
  }
  char* source = msAlloc((size_t)size + 1);
  if (source == NULL) {
    msStateSetOom(L);
    fclose(file);
    return NULL;
  }
  size_t readLen = fread(source, 1, (size_t)size, file);
  if (readLen != (size_t)size) {
    int sysErrno = errno;
    if (!ferror(file) || sysErrno == 0) {
      sysErrno = EIO;
    }
    msFree(source);
    fclose(file);
    msRaiseOSError(L, sysErrno, "%s", path);
    return NULL;
  }
  fclose(file);
  source[readLen] = '\0';
  *outLen = readLen;
  return source;
}

static void msEvalSetDiagnostics(MsState* L, const struct MsDiagList* diags) {
  size_t count = msDiagListCount(diags);
  if (count == 0) {
    msStateSetError(L, MS_ERROR_SYNTAX, "syntax error", strlen("syntax error"));
    return;
  }
  size_t total = 0;
  for (size_t i = 0; i < count; ++i) {
    total += (size_t)msDiagFormat(msDiagListAt(diags, i), NULL, 0);
    if (i + 1 < count) {
      ++total;
    }
  }
  char* message = msAlloc(total + 1);
  if (message == NULL) {
    msStateSetOom(L);
    return;
  }
  size_t offset = 0;
  for (size_t i = 0; i < count; ++i) {
    int written = msDiagFormat(msDiagListAt(diags, i), message + offset, total + 1 - offset);
    offset += (size_t)written;
    if (i + 1 < count) {
      message[offset++] = '\n';
    }
  }
  message[offset] = '\0';
  msStateSetError(L, MS_ERROR_SYNTAX, message, total);
  msFree(message);
}

static MsResult msEvalSourceInModule(MsState* L, struct MsModule* module, const char* source,
    size_t sourceLen, const char* chunkName, uint32_t flags) {
  if (L == NULL || module == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (source == NULL || chunkName == NULL) {
    msRaiseRuntimeError(L, "module evaluation requires source and chunk name");
    return MS_ERROR_RUNTIME;
  }
  msStateClearError(L);
  msGcDisable(L);
  struct MsDiagList diags;
  MsResult result = msDiagListInit(&diags, chunkName);
  if (result != MS_OK) {
    msStateSetOom(L);
    msGcEnable(L);
    return result;
  }
  struct MsLexer lexer;
  struct MsAstArena arena;
  struct MsParser parser;
  struct MsCompiler compiler;
  struct MsAst* root = NULL;
  struct MsProto* proto = NULL;
  msLexerInit(&lexer, source, sourceLen, chunkName, &diags);
  msAstArenaInit(&arena);
  msParserInit(&parser, &lexer, &arena, &diags);
  msCompilerInit(&compiler, &L->heap, &diags, chunkName, flags);
  msCompilerSetState(&compiler, L);

  result = msParserParse(&parser, &root);
  if (result == MS_OK) {
    result = msCompilerCompile(&compiler, root, &proto);
  }
  msCompilerDestroy(&compiler);
  msAstArenaDestroy(&arena);
  msLexerDestroy(&lexer);

  if (result == MS_ERROR_SYNTAX) {
    msEvalSetDiagnostics(L, &diags);
    result = msStateErrorResult(L);
  } else if (result != MS_OK && msStateErrorResult(L) == MS_OK) {
    msStateSetOom(L);
  }
  msDiagListDestroy(&diags);
  bool rooted = false;
  if (result == MS_OK) {
    result = msGcRootPush(L, (struct MsObject*)proto);
    rooted = result == MS_OK;
  }
  if (rooted) {
    msGcEnable(L);
    if (msStateErrorResult(L) != MS_OK) {
      result = msStateErrorResult(L);
    }
  }
  if (result == MS_OK) {
    struct MsObject* ignored = NULL;
    int entryTop = L->main.stackTop;
    result = msCallProtoInModule(L, &L->main, module, proto, 0, NULL, &ignored);
    L->main.stackTop = entryTop;
  }
  if (rooted) {
    msGcRootPop(L);
  }
  msProtoFree(proto);
  if (!rooted) {
    msGcEnable(L);
    if (msStateErrorResult(L) != MS_OK) {
      result = msStateErrorResult(L);
    }
  }
  return result;
}

static MsResult msEvalEnsureMain(MsState* L, const char* scriptPath) {
  if (L->mainModule != NULL) {
    return MS_OK;
  }
  struct MsObject* module = msModulesNewMain(L, scriptPath);
  if (module == NULL) {
    return msStateErrorResult(L);
  }
  L->mainModule = module;
  return MS_OK;
}

MsResult msEvalSourceWithFlags(MsState* L, const char* source, size_t sourceLen,
    const char* chunkName, uint32_t flags) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  MsResult result = msEvalEnsureMain(L, NULL);
  if (result != MS_OK) {
    return result;
  }
  return msEvalSourceInModule(L, (struct MsModule*)L->mainModule, source, sourceLen, chunkName, flags);
}

MsResult msEvalSource(MsState* L, const char* source, size_t sourceLen, const char* chunkName) {
  return msEvalSourceWithFlags(L, source, sourceLen, chunkName, MS_COMPILE_DEFAULT);
}

MsResult msEvalFileInModule(MsState* L, struct MsModule* module, const char* filePath) {
  if (L == NULL || module == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (filePath == NULL) {
    msRaiseRuntimeError(L, "module evaluation requires a path");
    return MS_ERROR_RUNTIME;
  }
  char* normalized = msPathNormalize(filePath);
  if (normalized == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  size_t sourceLen = 0;
  char* source = msEvalReadFile(L, normalized, &sourceLen);
  if (source == NULL) {
    msFree(normalized);
    return msStateErrorResult(L);
  }
  MsResult result = msEvalSourceInModule(L, module, source, sourceLen, normalized, MS_COMPILE_DEFAULT);
  msFree(source);
  msFree(normalized);
  return result;
}

MsResult msEvalFile(MsState* L, const char* path) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (path == NULL) {
    msRaiseRuntimeError(L, "msEvalFile() requires a path");
    return MS_ERROR_RUNTIME;
  }
  char* normalized = msPathNormalize(path);
  if (normalized == NULL) {
    msStateSetOom(L);
    return msStateErrorResult(L);
  }
  MsResult result = msEvalEnsureMain(L, normalized);
  msFree(normalized);
  if (result == MS_OK) {
    result = msEvalFileInModule(L, (struct MsModule*)L->mainModule, path);
  }
  return result;
}
