#include "stdlib/strings/ms_mod_strings.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <mslang/error.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "object/ms_ctype.h"
#include "object/ms_list.h"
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

static bool stringsBinaryStrings(MsState* L, int64_t argc, struct MsObject** argv, const char* name,
    const struct MsString** text, const struct MsString** part) {
  if (argc != 2 || argv == NULL || argv[0] == NULL || argv[1] == NULL
      || msObjectTag(argv[0]) != MS_TYPE_STRING || msObjectTag(argv[1]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "strings.%s() requires exactly two str arguments", name);
    return false;
  }
  *text = (const struct MsString*)argv[0];
  *part = (const struct MsString*)argv[1];
  return true;
}

static struct MsObject* stringsContains(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = NULL;
  const struct MsString* part = NULL;
  if (!stringsBinaryStrings(L, argc, argv, "contains", &text, &part)) {
    return NULL;
  }
  bool found = msStrOpIndex(msStringData(text), msStringByteLen(text),
      msStringData(part), msStringByteLen(part)) >= 0;
  return msNewBool(L, found);
}

static struct MsObject* stringsHasPrefix(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = NULL;
  const struct MsString* part = NULL;
  if (!stringsBinaryStrings(L, argc, argv, "hasPrefix", &text, &part)) {
    return NULL;
  }
  size_t textLen = msStringByteLen(text);
  size_t partLen = msStringByteLen(part);
  bool found = partLen <= textLen && memcmp(msStringData(text), msStringData(part), partLen) == 0;
  return msNewBool(L, found);
}

static struct MsObject* stringsHasSuffix(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = NULL;
  const struct MsString* part = NULL;
  if (!stringsBinaryStrings(L, argc, argv, "hasSuffix", &text, &part)) {
    return NULL;
  }
  size_t textLen = msStringByteLen(text);
  size_t partLen = msStringByteLen(part);
  bool found = partLen <= textLen
      && memcmp(msStringData(text) + textLen - partLen, msStringData(part), partLen) == 0;
  return msNewBool(L, found);
}

static struct MsObject* stringsIndex(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool last) {
  const struct MsString* text = NULL;
  const struct MsString* part = NULL;
  if (!stringsBinaryStrings(L, argc, argv, name, &text, &part)) {
    return NULL;
  }
  const char* textData = msStringData(text);
  size_t textLen = msStringByteLen(text);
  size_t partLen = msStringByteLen(part);
  int64_t byteOffset = last
      ? msStrOpLastIndex(textData, textLen, msStringData(part), partLen)
      : msStrOpIndex(textData, textLen, msStringData(part), partLen);
  if (byteOffset < 0) {
    return msNewInt(L, -1);
  }
  if (last && partLen == 0) {
    return msNewInt(L, (int64_t)msUtf8RuneCount(textData, textLen));
  }
  return msNewInt(L, (int64_t)msUtf8ByteToRuneIndex(textData, textLen, (size_t)byteOffset));
}

static struct MsObject* stringsIndexOf(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsIndex(L, argc, argv, "indexOf", false);
}

static struct MsObject* stringsLastIndexOf(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsIndex(L, argc, argv, "lastIndexOf", true);
}

static struct MsObject* stringsCount(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = NULL;
  const struct MsString* part = NULL;
  if (!stringsBinaryStrings(L, argc, argv, "count", &text, &part)) {
    return NULL;
  }
  size_t count = msStrOpCount(msStringData(text), msStringByteLen(text),
      msStringData(part), msStringByteLen(part));
  if (count > INT64_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  return msNewInt(L, (int64_t)count);
}

static struct MsObject* stringsListFromSlices(MsState* L, const struct MsStrSlice* slices,
    size_t count) {
  if (count > INT64_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = msNewList(L, (int64_t)count);
  if (result == NULL) {
    return NULL;
  }
  if (msGcRootPush(L, result) != MS_OK) {
    result = NULL;
  }
  for (size_t i = 0; result != NULL && i < count; ++i) {
    struct MsObject* item = msNewStringN(L, slices[i].data, slices[i].len);
    if (item == NULL || msGcRootPush(L, item) != MS_OK) {
      result = NULL;
      break;
    }
    if (msListAppendValue(L, (struct MsList*)result, item) != MS_OK) {
      result = NULL;
    }
    msGcRootPop(L);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}

static struct MsObject* stringsSplitCommon(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool limited, bool fields) {
  int64_t expected = fields ? 1 : (limited ? 3 : 2);
  if (argc != expected || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING
      || (!fields && (argv[1] == NULL || msObjectTag(argv[1]) != MS_TYPE_STRING))
      || (limited && (argv[2] == NULL || msObjectTag(argv[2]) != MS_TYPE_INT))) {
    msRaiseTypeError(L, "strings.%s() received invalid arguments", name);
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[0];
  const char* sep = fields ? NULL : msStringData((const struct MsString*)argv[1]);
  size_t sepLen = fields ? 0 : msStringByteLen((const struct MsString*)argv[1]);
  int64_t maxPieces = limited ? msIntWordValue(argv[2]) : -1;
  struct MsStrSlice* slices = NULL;
  size_t count = 0;
  MsResult status = fields
      ? msStrOpFields(msStringData(text), msStringByteLen(text), &slices, &count)
      : msStrOpSplit(msStringData(text), msStringByteLen(text), sep, sepLen, maxPieces, &slices, &count);
  if (!stringsMapStatus(L, status)) {
    msFree(slices);
    return NULL;
  }
  struct MsObject* result = stringsListFromSlices(L, slices, count);
  msFree(slices);
  return result;
}

static struct MsObject* stringsSplit(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsSplitCommon(L, argc, argv, "split", false, false);
}

static struct MsObject* stringsSplitN(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsSplitCommon(L, argc, argv, "splitN", true, false);
}

static struct MsObject* stringsFields(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsSplitCommon(L, argc, argv, "fields", false, true);
}

static struct MsObject* stringsJoin(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 2 || argv == NULL || argv[0] == NULL || argv[1] == NULL
      || msObjectTag(argv[0]) != MS_TYPE_LIST || msObjectTag(argv[1]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "strings.join() requires a list[str] and str separator");
    return NULL;
  }
  const struct MsList* list = (const struct MsList*)argv[0];
  for (int64_t i = 0; i < list->len; ++i) {
    if (list->items[i] == NULL || msObjectTag(list->items[i]) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "strings.join() list elements must all be str");
      return NULL;
    }
  }
  const struct MsString* separator = (const struct MsString*)argv[1];
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = MS_OK;
  for (int64_t i = 0; i < list->len && status == MS_OK; ++i) {
    if (i > 0) {
      status = msStrBufPut(&buffer, msStringData(separator), msStringByteLen(separator));
    }
    const struct MsString* item = (const struct MsString*)list->items[i];
    if (status == MS_OK) {
      status = msStrBufPut(&buffer, msStringData(item), msStringByteLen(item));
    }
  }
  if (!stringsMapStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return stringsBoxBuffer(L, &buffer);
}

static struct MsObject* stringsReplace(MsState* L, int64_t argc, struct MsObject** argv) {
  if ((argc != 3 && argc != 4) || argv == NULL || argv[0] == NULL || argv[1] == NULL || argv[2] == NULL
      || msObjectTag(argv[0]) != MS_TYPE_STRING || msObjectTag(argv[1]) != MS_TYPE_STRING
      || msObjectTag(argv[2]) != MS_TYPE_STRING
      || (argc == 4 && (argv[3] == NULL || msObjectTag(argv[3]) != MS_TYPE_INT))) {
    msRaiseTypeError(L, "strings.replace() requires three str arguments and optional int count");
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[0];
  const struct MsString* oldString = (const struct MsString*)argv[1];
  const struct MsString* newString = (const struct MsString*)argv[2];
  int64_t count = argc == 4 ? msIntWordValue(argv[3]) : -1;
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = msStrOpReplace(msStringData(text), msStringByteLen(text),
      msStringData(oldString), msStringByteLen(oldString), msStringData(newString),
      msStringByteLen(newString), count, &buffer);
  if (!stringsMapStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return stringsBoxBuffer(L, &buffer);
}

static struct MsObject* stringsTrimSpace(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 1 || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "strings.trimSpace() requires exactly one str");
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[0];
  struct MsStrSlice trimmed = msStrOpTrimSpace(msStringData(text), msStringByteLen(text));
  return msNewStringN(L, trimmed.data, trimmed.len);
}

static struct MsObject* stringsTrim(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = NULL;
  const struct MsString* cutset = NULL;
  if (!stringsBinaryStrings(L, argc, argv, "trim", &text, &cutset)) {
    return NULL;
  }
  struct MsStrSlice trimmed = msStrOpTrimCutset(msStringData(text), msStringByteLen(text),
      msStringData(cutset), msStringByteLen(cutset));
  return msNewStringN(L, trimmed.data, trimmed.len);
}

static struct MsObject* stringsTrimAffix(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool prefix) {
  const struct MsString* text = NULL;
  const struct MsString* affix = NULL;
  if (!stringsBinaryStrings(L, argc, argv, name, &text, &affix)) {
    return NULL;
  }
  const char* textData = msStringData(text);
  size_t textLen = msStringByteLen(text);
  size_t affixLen = msStringByteLen(affix);
  struct MsStrSlice result = {.data = textData, .len = textLen};
  if (affixLen <= textLen) {
    if (prefix && memcmp(textData, msStringData(affix), affixLen) == 0) {
      result.data += affixLen;
      result.len -= affixLen;
    } else if (!prefix && memcmp(textData + textLen - affixLen, msStringData(affix), affixLen) == 0) {
      result.len -= affixLen;
    }
  }
  return msNewStringN(L, result.data, result.len);
}

static struct MsObject* stringsTrimPrefix(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsTrimAffix(L, argc, argv, "trimPrefix", true);
}

static struct MsObject* stringsTrimSuffix(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsTrimAffix(L, argc, argv, "trimSuffix", false);
}

static struct MsObject* stringsRepeat(MsState* L, int64_t argc, struct MsObject** argv) {
  if (argc != 2 || argv == NULL || argv[0] == NULL || argv[1] == NULL
      || msObjectTag(argv[0]) != MS_TYPE_STRING || msObjectTag(argv[1]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "strings.repeat() requires a str and int count");
    return NULL;
  }
  int64_t count = msIntWordValue(argv[1]);
  if (count < 0) {
    msRaiseValueError(L, "strings.repeat() count must be non-negative");
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[0];
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = msStrOpRepeat(msStringData(text), msStringByteLen(text), count, &buffer);
  if (!stringsMapStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return stringsBoxBuffer(L, &buffer);
}

static struct MsObject* stringsPad(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool left) {
  if ((argc != 2 && argc != 3) || argv == NULL || argv[0] == NULL || argv[1] == NULL
      || msObjectTag(argv[0]) != MS_TYPE_STRING || msObjectTag(argv[1]) != MS_TYPE_INT
      || (argc == 3 && (argv[2] == NULL || msObjectTag(argv[2]) != MS_TYPE_STRING))) {
    msRaiseTypeError(L, "strings.%s() requires str, int width, and optional str pad", name);
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[0];
  const char* padData = " ";
  size_t padLen = 1;
  if (argc == 3) {
    const struct MsString* padString = (const struct MsString*)argv[2];
    padData = msStringData(padString);
    padLen = msStringByteLen(padString);
  }
  uint32_t padRune = 0;
  int consumed = msUtf8DecodeRune(padData, padLen, &padRune);
  if (consumed == 0 || (size_t)consumed != padLen) {
    msRaiseValueError(L, "strings.%s() pad must contain exactly one code point", name);
    return NULL;
  }
  int64_t width = msIntWordValue(argv[1]);
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = left
      ? msStrOpPadLeft(msStringData(text), msStringByteLen(text), width, padRune, &buffer)
      : msStrOpPadRight(msStringData(text), msStringByteLen(text), width, padRune, &buffer);
  if (!stringsMapStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return stringsBoxBuffer(L, &buffer);
}

static struct MsObject* stringsPadLeft(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsPad(L, argc, argv, "padLeft", true);
}

static struct MsObject* stringsPadRight(MsState* L, int64_t argc, struct MsObject** argv) {
  return stringsPad(L, argc, argv, "padRight", false);
}

struct MsStrBuilder {
  struct MsStrBuf buf;
};

static struct MsStrBuilder* stringsBuilderData(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, int64_t expected) {
  if (argc != expected || argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_C_TYPE
      || msCTypeFromInstance(argv[0]) != msCTypeFind(L, "StringBuilder")) {
    msRaiseTypeError(L, "StringBuilder.%s() received invalid arguments", name);
    return NULL;
  }
  return (struct MsStrBuilder*)msCInstanceData(argv[0]);
}

static struct MsObject* stringsBuilderWrite(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsStrBuilder* builder = stringsBuilderData(L, argc, argv, "write", 2);
  if (builder == NULL) {
    return NULL;
  }
  if (argv[1] == NULL || msObjectTag(argv[1]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "StringBuilder.write() requires exactly one str");
    return NULL;
  }
  const struct MsString* text = (const struct MsString*)argv[1];
  MsResult status = msStrBufPut(&builder->buf, msStringData(text), msStringByteLen(text));
  if (!stringsMapStatus(L, status)) {
    return NULL;
  }
  return argv[0];
}

static struct MsObject* stringsBuilderToString(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsStrBuilder* builder = stringsBuilderData(L, argc, argv, "toString", 1);
  if (builder == NULL) {
    return NULL;
  }
  return msNewStringN(L, builder->buf.data, builder->buf.len);
}

static void stringsBuilderFinalize(struct MsObject* instance) {
  struct MsStrBuilder* builder = (struct MsStrBuilder*)msCInstanceData(instance);
  msStrBufFree(&builder->buf);
}

static struct MsObject* stringsBuilderRepr(MsState* L, struct MsObject* instance) {
  struct MsStrBuilder* builder = (struct MsStrBuilder*)msCInstanceData(instance);
  return msNewStringN(L, builder->buf.data, builder->buf.len);
}

static const MsMethodDef stringsBuilderMethods[] = {
  {"toString", stringsBuilderToString, "toString() -> str"},
  {"write", stringsBuilderWrite, "write(s) -> StringBuilder"},
  {NULL, NULL, NULL},
};

static const MsTypeDef stringsBuilderTypeDef = {
  .name = "StringBuilder",
  .instanceSize = sizeof(struct MsStrBuilder),
  .init = NULL,
  .finalize = stringsBuilderFinalize,
  .toString = stringsBuilderRepr,
  .methods = stringsBuilderMethods,
};

static struct MsObject* stringsBuilder(MsState* L, int64_t argc, struct MsObject** argv) {
  (void)argv;
  if (argc != 0) {
    msRaiseTypeError(L, "strings.builder() takes no arguments");
    return NULL;
  }
  struct MsCType* type = msCTypeFind(L, "StringBuilder");
  if (type == NULL) {
    msRaiseRuntimeError(L, "StringBuilder type is not registered");
    return NULL;
  }
  struct MsObject* instance = msNewCInstance(L, type);
  if (instance == NULL) {
    return NULL;
  }
  struct MsStrBuilder* builder = (struct MsStrBuilder*)msCInstanceData(instance);
  msStrBufInit(&builder->buf);
  return instance;
}

static const MsMethodDef stringsMethods[] = {
  {"builder", stringsBuilder, "builder() -> StringBuilder"},
  {"contains", stringsContains, "contains(s, sub) -> bool"},
  {"count", stringsCount, "count(s, sub) -> int"},
  {"fields", stringsFields, "fields(s) -> list[str]"},
  {"hasPrefix", stringsHasPrefix, "hasPrefix(s, prefix) -> bool"},
  {"hasSuffix", stringsHasSuffix, "hasSuffix(s, suffix) -> bool"},
  {"indexOf", stringsIndexOf, "indexOf(s, sub) -> int"},
  {"join", stringsJoin, "join(xs, sep) -> str"},
  {"lastIndexOf", stringsLastIndexOf, "lastIndexOf(s, sub) -> int"},
  {"padLeft", stringsPadLeft, "padLeft(s, width, pad) -> str"},
  {"padRight", stringsPadRight, "padRight(s, width, pad) -> str"},
  {"repeat", stringsRepeat, "repeat(s, n) -> str"},
  {"replace", stringsReplace, "replace(s, old, new, n) -> str"},
  {"split", stringsSplit, "split(s, sep) -> list[str]"},
  {"splitN", stringsSplitN, "splitN(s, sep, n) -> list[str]"},
  {"title", stringsTitle, "title(s) -> str"},
  {"toLower", stringsToLower, "toLower(s) -> str"},
  {"toUpper", stringsToUpper, "toUpper(s) -> str"},
  {"trim", stringsTrim, "trim(s, cutset) -> str"},
  {"trimPrefix", stringsTrimPrefix, "trimPrefix(s, prefix) -> str"},
  {"trimSpace", stringsTrimSpace, "trimSpace(s) -> str"},
  {"trimSuffix", stringsTrimSuffix, "trimSuffix(s, suffix) -> str"},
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
  if (result == MS_OK && msCTypeFind(L, "StringBuilder") == NULL) {
    if (msDefineType(L, &stringsBuilderTypeDef) == NULL) {
      result = msStateErrorResult(L);
    }
  }
  return result;
}
