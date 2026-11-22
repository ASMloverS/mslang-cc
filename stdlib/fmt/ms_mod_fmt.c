#include "stdlib/fmt/ms_mod_fmt.h"

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <mslang/call.h>
#include <mslang/error.h>

#include "gc/ms_gc.h"
#include "object/ms_format.h"
#include "object/ms_module.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

static MsResult fmtFormat(MsState* L, const char* functionName, int64_t argc, struct MsObject** argv,
    int64_t formatIndex, struct MsStrBuf* buffer) {
  if (argc <= formatIndex || argv == NULL || argv[formatIndex] == NULL
      || msObjectTag(argv[formatIndex]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "%s() requires a str format", functionName);
    return msStateErrorResult(L);
  }
  const struct MsString* formatString = (const struct MsString*)argv[formatIndex];
  const char* format = msStringData(formatString);
  size_t formatLen = msStringByteLen(formatString);
  msStrBufInit(buffer);
  MsResult status = msFormatGo(L, format, formatLen, argc - formatIndex - 1, argv + formatIndex + 1, buffer);
  if (status != MS_OK) {
    msStrBufFree(buffer);
  }
  return status;
}

static struct MsObject* fmtSprintf(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsStrBuf buffer;
  if (fmtFormat(L, "sprintf", argc, argv, 0, &buffer) != MS_OK) {
    return NULL;
  }
  struct MsObject* result = msNewStringN(L, buffer.data, buffer.len);
  msStrBufFree(&buffer);
  return result;
}

static struct MsObject* fmtPrintf(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsStrBuf buffer;
  if (fmtFormat(L, "printf", argc, argv, 0, &buffer) != MS_OK) {
    return NULL;
  }
  const char* data = buffer.data == NULL ? "" : buffer.data;
  size_t written = fwrite(data, 1, buffer.len, stdout);
  size_t length = buffer.len;
  msStrBufFree(&buffer);
  if (written != length) {
    msRaiseRuntimeError(L, "printf() short write");
    return NULL;
  }
  return msNewInt(L, (int64_t)length);
}

static struct MsObject* fmtFprintf(MsState* L, int64_t argc, struct MsObject** argv) {
  size_t rootDepth = L->gc.rootCount;
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  struct MsObject* result = NULL;
  if (argc < 2 || argv == NULL || argv[0] == NULL) {
    msRaiseTypeError(L, "fprintf() requires a writer and str format");
    goto cleanup;
  }
  if (!msHasAttr(L, argv[0], "write")) {
    if (msStateErrorResult(L) == MS_OK) {
      msRaiseTypeError(L, "fprintf() writer must have a write(str) method");
    }
    goto cleanup;
  }
  if (fmtFormat(L, "fprintf", argc, argv, 1, &buffer) != MS_OK) {
    goto cleanup;
  }
  struct MsObject* text = msNewStringN(L, buffer.data, buffer.len);
  if (text == NULL) {
    goto cleanup;
  }
  if (msGcRootPush(L, text) != MS_OK) {
    goto cleanup;
  }
  result = msCallMethod(L, argv[0], "write", 1, &text);
  if (result == NULL) {
    goto cleanup;
  }
  if (msObjectTag(result) != MS_TYPE_INT) {
    msRaiseTypeError(L, "fprintf() writer.write() must return int");
    result = NULL;
  }

cleanup:
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  msStrBufFree(&buffer);
  return result;
}

static const MsMethodDef fmtMethods[] = {
  {"printf", fmtPrintf, "printf(format, ...) -> int"},
  {"sprintf", fmtSprintf, "sprintf(format, ...) -> str"},
  {"fprintf", fmtFprintf, "fprintf(writer, format, ...) -> int"},
  {NULL, NULL, NULL},
};

static const MsModuleDef fmtModuleDef = {
  "fmt", "formatted output (printf/sprintf/fprintf)", fmtMethods,
};

const MsModuleDef* mslangInit_fmt(void) {
  return &fmtModuleDef;
}

MsResult msFmtRegister(MsState* L) {
  MsResult result = msRegisterModule(L, mslangInit_fmt());
  if (result != MS_OK) {
    return result;
  }
  struct MsObject* module = msModuleFind(L, "fmt");
  if (module == NULL) {
    if (msStateErrorResult(L) == MS_OK) {
      msRaiseRuntimeError(L, "registered module 'fmt' is missing");
    }
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  result = msGcRootPush(L, module);
  if (result == MS_OK) {
    msSetGlobal(L, "fmt", module);
    result = msStateErrorResult(L);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}
