#include "stdlib/strings/ms_mod_strings.h"

#include <stddef.h>
#include <stdint.h>

#include <mslang/error.h>

#include "gc/ms_gc.h"
#include "object/ms_module.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

static struct MsObject* stringsBoxBuffer(MsState* L, struct MsStrBuf* buffer) {
  struct MsObject* result = msNewStringN(L, buffer->data, buffer->len);
  msStrBufFree(buffer);
  return result;
}

static bool stringsMapStatus(MsState* L, MsResult status) {
  if (status == MS_OK) {
    return true;
  }
  if (status == MS_ERROR_OOM) {
    msStateSetOom(L);
  } else {
    msRaiseRuntimeError(L, "invalid UTF-8 string operation");
  }
  return false;
}

static struct MsObject* stringsCase(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, int mode) {
  if (argc != 1 || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "strings.%s() requires exactly one str", name);
    return NULL;
  }
  const struct MsString* string = (const struct MsString*)argv[0];
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  const char* data = msStringData(string);
  size_t len = msStringByteLen(string);
  MsResult status = MS_OK;
  if (mode == 0) {
    status = msStrOpToUpper(data, len, &buffer);
  } else if (mode == 1) {
    status = msStrOpToLower(data, len, &buffer);
  } else {
    status = msStrOpTitle(data, len, &buffer);
  }
  if (!stringsMapStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return stringsBoxBuffer(L, &buffer);
}

static struct MsObject* stringsToUpper(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsCase(L, argc, argv, "toUpper", 0);
}

static struct MsObject* stringsToLower(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsCase(L, argc, argv, "toLower", 1);
}

static struct MsObject* stringsTitle(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsCase(L, argc, argv, "title", 2);
}

static const MsMethodDef stringsMethods[] = {
  {"title", stringsTitle, "title(s) -> str"},
  {"toLower", stringsToLower, "toLower(s) -> str"},
  {"toUpper", stringsToUpper, "toUpper(s) -> str"},
  {NULL, NULL, NULL},
};

static const MsModuleDef stringsModuleDef = {
  "strings", "UTF-8 string utilities", stringsMethods,
};

const MsModuleDef* mslangInit_strings(void) {
  return &stringsModuleDef;
}

MsResult msStringsRegister(MsState* L) {
  MsResult result = msRegisterModule(L, mslangInit_strings());
  if (result != MS_OK) {
    return result;
  }
  struct MsObject* module = msModuleFind(L, "strings");
  if (module == NULL) {
    if (msStateErrorResult(L) == MS_OK) {
      msRaiseRuntimeError(L, "registered module 'strings' is missing");
    }
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  result = msGcRootPush(L, module);
  if (result == MS_OK) {
    msSetGlobal(L, "strings", module);
    result = msStateErrorResult(L);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}
