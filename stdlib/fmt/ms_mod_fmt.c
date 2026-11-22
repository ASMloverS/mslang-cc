#include "stdlib/fmt/ms_mod_fmt.h"

#include <stddef.h>
#include <stdint.h>

#include <mslang/error.h>

#include "object/ms_format.h"
#include "object/ms_module.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

static struct MsObject* fmtSprintf(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc < 1 || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "sprintf() requires a str format");
    return NULL;
  }
  const struct MsString* formatString = (const struct MsString*)argv[0];
  const char* format = msStringData(formatString);
  size_t formatLen = msStringByteLen(formatString);
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = msFormatGo(L, format, formatLen, argc - 1, argv + 1, &buffer);
  if (status != MS_OK) {
    msStrBufFree(&buffer);
    return NULL;
  }
  struct MsObject* result = msNewStringN(L, buffer.data, buffer.len);
  msStrBufFree(&buffer);
  return result;
}

static const MsMethodDef fmtMethods[] = {
  {"sprintf", fmtSprintf, "sprintf(format, ...) -> str"},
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
