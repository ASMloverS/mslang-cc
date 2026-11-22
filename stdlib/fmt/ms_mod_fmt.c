#include "stdlib/fmt/ms_mod_fmt.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <mslang/error.h>

#include "core/ms_memory.h"
#include "object/ms_module.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

struct MsFmtBuffer {
  char* data;
  size_t len;
  size_t cap;
};

static bool msFmtBufferAppend(MsState* L, struct MsFmtBuffer* buffer, const char* data, size_t len) {
  if (len > SIZE_MAX - buffer->len) {
    msStateSetOom(L);
    return false;
  }
  size_t required = buffer->len + len;
  if (required > buffer->cap) {
    size_t newCap = buffer->cap == 0 ? 64 : buffer->cap;
    while (newCap < required) {
      if (newCap > SIZE_MAX / 2) {
        newCap = required;
        break;
      }
      newCap *= 2;
    }
    char* newData = (char*)msRealloc(buffer->data, newCap);
    if (newData == NULL) {
      msStateSetOom(L);
      return false;
    }
    buffer->data = newData;
    buffer->cap = newCap;
  }
  if (len > 0) {
    memcpy(buffer->data + buffer->len, data, len);
  }
  buffer->len = required;
  return true;
}

static struct MsObject* fmtSprintf(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc < 1 || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "sprintf() requires a str format");
    return NULL;
  }
  const struct MsString* formatString = (const struct MsString*)argv[0];
  const char* format = msStringData(formatString);
  size_t formatLen = msStringByteLen(formatString);
  struct MsFmtBuffer buffer = {0};
  size_t offset = 0;
  while (offset < formatLen && msStateErrorResult(L) == MS_OK) {
    if (format[offset] != '%') {
      size_t literalStart = offset;
      while (offset < formatLen && format[offset] != '%') {
        ++offset;
      }
      (void)msFmtBufferAppend(L, &buffer, format + literalStart, offset - literalStart);
      continue;
    }
    if (offset + 1 < formatLen && format[offset + 1] == '%') {
      (void)msFmtBufferAppend(L, &buffer, "%", 1);
      offset += 2;
      continue;
    }
    msRaiseValueError(L, "sprintf() supports only literal text and %%%% in this version");
  }
  if (msStateErrorResult(L) == MS_OK && argc != 1) {
    msRaiseValueError(L, "sprintf() received arguments unused by the format");
  }
  if (msStateErrorResult(L) != MS_OK) {
    msFree(buffer.data);
    return NULL;
  }
  struct MsObject* result = msNewStringN(L, buffer.data, buffer.len);
  msFree(buffer.data);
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
