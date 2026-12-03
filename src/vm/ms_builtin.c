#include "vm/ms_builtin.h"

#include <errno.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_bigint.h"
#include "object/ms_class.h"
#include "object/ms_ctype.h"
#include "object/ms_dict.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_module.h"
#include "object/ms_operator.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static bool msBuiltinBufferAppend(MsState* L, struct MsStrBuf* buffer,
    const char* data, size_t dataLen) {
  MsResult result = msStrBufPut(buffer, data, dataLen);
  if (result == MS_ERROR_OOM) {
    msStateSetOom(L);
  } else if (result != MS_OK) {
    msRaiseRuntimeError(L, "invalid string buffer append");
  }
  return result == MS_OK;
}

static bool msBuiltinBufferAppendChar(MsState* L, struct MsStrBuf* buffer, char c) {
  return msBuiltinBufferAppend(L, buffer, &c, 1);
}

static struct MsString* msBuiltinBufferFinish(MsState* L, struct MsStrBuf* buffer) {
  struct MsString* string = msStringNew(&L->heap, buffer->data, buffer->len);
  if (string == NULL) {
    msStateSetOom(L);
  }
  msStrBufFree(buffer);
  return string;
}

static bool msBuiltinWriteFloat(MsState* L, struct MsStrBuf* buffer, double value) {
  char candidate[64];
  for (int precision = 1; precision <= 17; ++precision) {
    int written = snprintf(candidate, sizeof(candidate), "%.*g", precision, value);
    if (written < 0 || (size_t)written >= sizeof(candidate)) {
      msRaiseRuntimeError(L, "failed to format float");
      return false;
    }
    char* end = NULL;
    double parsed = strtod(candidate, &end);
    if (*end == '\0' && memcmp(&parsed, &value, sizeof(value)) == 0) {
      break;
    }
  }
  if (!msBuiltinBufferAppend(L, buffer, candidate, strlen(candidate))) {
    return false;
  }
  if (isfinite(value) && strpbrk(candidate, ".eE") == NULL) {
    return msBuiltinBufferAppend(L, buffer, ".0", 2);
  }
  return true;
}

static bool msBuiltinWriteString(MsState* L, struct MsStrBuf* buffer,
    const struct MsString* string, bool repr) {
  if (!repr) {
    return msBuiltinBufferAppend(L, buffer, msStringData(string), msStringByteLen(string));
  }
  if (!msBuiltinBufferAppendChar(L, buffer, '"')) {
    return false;
  }
  static const char hex[] = "0123456789abcdef";
  const unsigned char* data = (const unsigned char*)msStringData(string);
  for (size_t i = 0; i < msStringByteLen(string); ++i) {
    unsigned char byte = data[i];
    const char* escape = NULL;
    switch (byte) {
      case '\\': escape = "\\\\"; break;
      case '"': escape = "\\\""; break;
      case '\n': escape = "\\n"; break;
      case '\r': escape = "\\r"; break;
      case '\t': escape = "\\t"; break;
      default: break;
    }
    if (escape != NULL) {
      if (!msBuiltinBufferAppend(L, buffer, escape, 2)) {
        return false;
      }
    } else if (byte < 0x20 || byte == 0x7f) {
      char control[] = {'\\', 'x', hex[byte >> 4], hex[byte & 0x0f]};
      if (!msBuiltinBufferAppend(L, buffer, control, sizeof(control))) {
        return false;
      }
    } else if (!msBuiltinBufferAppendChar(L, buffer, (char)byte)) {
      return false;
    }
  }
  return msBuiltinBufferAppendChar(L, buffer, '"');
}

static struct MsObject* msBuiltinCallInstanceMethod(MsState* L, struct MsObject* value,
    MsMagicId id) {
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = NULL;
  if (msMagicCall(L, value, id, 0, NULL, &result) == MS_OK && result != NULL) {
    if (msVmRootPush(L, result) != MS_OK) {
      result = NULL;
    } else if (msObjectTag(result) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "%s() must return str", msStringData(L->magicNames[id]));
      result = NULL;
    }
  }
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
  return result;
}

static bool msBuiltinWriteInstance(MsState* L, struct MsStrBuf* buffer,
    const struct MsObject* value, bool repr) {
  struct MsObject* mutableValue = (struct MsObject*)value;
  struct MsObject* text = msBuiltinCallInstanceMethod(L, mutableValue,
      repr ? MS_MAGIC_REPR : MS_MAGIC_STR);
  if (text == NULL && !repr && msStateErrorResult(L) == MS_OK) {
    text = msBuiltinCallInstanceMethod(L, mutableValue, MS_MAGIC_REPR);
  }
  if (text != NULL) {
    size_t rootDepth = L->gc.rootCount;
    if (msVmRootPush(L, text) != MS_OK) {
      return false;
    }
    bool written = msBuiltinBufferAppend(L, buffer, msStringData((const struct MsString*)text),
        msStringByteLen((const struct MsString*)text));
    while (L->gc.rootCount > rootDepth) {
      msVmRootPop(L);
    }
    return written;
  }
  if (msStateErrorResult(L) != MS_OK) {
    return false;
  }
  const struct MsInstance* instance = (const struct MsInstance*)value;
  return msBuiltinBufferAppendChar(L, buffer, '<')
      && msBuiltinBufferAppend(L, buffer, msStringData(instance->klass->type.name),
          msStringByteLen(instance->klass->type.name))
      && msBuiltinBufferAppend(L, buffer, " instance>", 10);
}

static bool msBuiltinWriteCInstance(MsState* L, struct MsStrBuf* buffer,
    const struct MsObject* value) {
  struct MsCType* type = msCTypeFromInstance(value);
  if (type != NULL && type->toString != NULL) {
    struct MsObject* text = type->toString(L, (struct MsObject*)value);
    if (text == NULL) {
      if (msStateErrorResult(L) == MS_OK) {
        msRaiseRuntimeError(L, "C type toString returned no value");
      }
      return false;
    }
    if (msObjectTag(text) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "C type toString must return str");
      return false;
    }
    size_t rootDepth = L->gc.rootCount;
    if (msVmRootPush(L, text) != MS_OK) {
      return false;
    }
    bool written = msBuiltinBufferAppend(L, buffer, msStringData((const struct MsString*)text),
        msStringByteLen((const struct MsString*)text));
    while (L->gc.rootCount > rootDepth) {
      msVmRootPop(L);
    }
    return written;
  }
  return msBuiltinBufferAppendChar(L, buffer, '<')
      && msBuiltinBufferAppend(L, buffer, msStringData(type->name), msStringByteLen(type->name))
      && msBuiltinBufferAppend(L, buffer, " object>", 8);
}

static bool msBuiltinWriteValue(MsState* L, struct MsStrBuf* buffer,
    const struct MsObject* value, bool repr) {
  switch (msObjectTag(value)) {
    case MS_TYPE_NIL:
      return msBuiltinBufferAppend(L, buffer, "nil", 3);
    case MS_TYPE_BOOL:
      if (msBoolValue(value)) {
        return msBuiltinBufferAppend(L, buffer, "true", 4);
      }
      return msBuiltinBufferAppend(L, buffer, "false", 5);
    case MS_TYPE_INT: {
      MsResult result = msBigintFormat(value, 10, buffer);
      if (result == MS_ERROR_OOM) {
        msStateSetOom(L);
      } else if (result != MS_OK) {
        msRaiseRuntimeError(L, "failed to format int");
      }
      return result == MS_OK;
    }
    case MS_TYPE_FLOAT:
      return msBuiltinWriteFloat(L, buffer, msFloatValue(value));
    case MS_TYPE_STRING:
      return msBuiltinWriteString(L, buffer, (const struct MsString*)value, repr);
    case MS_TYPE_LIST: {
      const struct MsList* list = (const struct MsList*)value;
      if (!msBuiltinBufferAppendChar(L, buffer, '[')) {
        return false;
      }
      for (int64_t i = 0; i < msListLen(list); ++i) {
        if ((i > 0 && !msBuiltinBufferAppend(L, buffer, ", ", 2))
            || !msBuiltinWriteValue(L, buffer, list->items[i], true)) {
          return false;
        }
      }
      return msBuiltinBufferAppendChar(L, buffer, ']');
    }
    case MS_TYPE_DICT: {
      const struct MsDict* dict = (const struct MsDict*)value;
      if (!msBuiltinBufferAppendChar(L, buffer, '{')) {
        return false;
      }
      int64_t cursor = 0;
      int64_t itemCount = 0;
      struct MsObject* key = NULL;
      struct MsObject* item = NULL;
      while (msDictNext(dict, &cursor, &key, &item)) {
        size_t rootDepth = L->gc.rootCount;
        MsResult rootResult = msVmRootPush(L, key);
        if (rootResult == MS_OK) {
          rootResult = msVmRootPush(L, item);
        }
        bool written = rootResult == MS_OK
            && (itemCount == 0 || msBuiltinBufferAppend(L, buffer, ", ", 2))
            && msBuiltinWriteValue(L, buffer, key, true)
            && msBuiltinBufferAppend(L, buffer, ": ", 2)
            && msBuiltinWriteValue(L, buffer, item, true);
        while (L->gc.rootCount > rootDepth) {
          msVmRootPop(L);
        }
        if (!written) {
          return false;
        }
        ++itemCount;
      }
      return msBuiltinBufferAppendChar(L, buffer, '}');
    }
    case MS_TYPE_C_FUNCTION: {
      const struct MsCFunctionObject* function = (const struct MsCFunctionObject*)value;
      return msBuiltinBufferAppend(L, buffer, "<builtin function ", 18)
          && msBuiltinBufferAppend(L, buffer, msStringData(function->name), msStringByteLen(function->name))
          && msBuiltinBufferAppendChar(L, buffer, '>');
    }
    case MS_TYPE_CLASS: {
      const struct MsType* type = (const struct MsType*)value;
      const char* prefix = msClassIsUserDefined(L, value) ? "<class '" : "<type '";
      return msBuiltinBufferAppend(L, buffer, prefix, strlen(prefix))
          && msBuiltinBufferAppend(L, buffer, msStringData(type->name), msStringByteLen(type->name))
          && msBuiltinBufferAppend(L, buffer, "'>", 2);
    }
    case MS_TYPE_INSTANCE:
      return msBuiltinWriteInstance(L, buffer, value, repr);
    case MS_TYPE_C_TYPE:
      return msBuiltinWriteCInstance(L, buffer, value);
    default:
      return msBuiltinBufferAppendChar(L, buffer, '<')
          && msBuiltinBufferAppend(L, buffer, msTypeTagName(msObjectTag(value)),
              strlen(msTypeTagName(msObjectTag(value))))
          && msBuiltinBufferAppendChar(L, buffer, '>');
  }
}

static struct MsString* msBuiltinStringValue(MsState* L, const struct MsObject* value, bool repr) {
  struct MsStrBuf buffer = {0};
  if (!msBuiltinWriteValue(L, &buffer, value, repr)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return msBuiltinBufferFinish(L, &buffer);
}

struct MsObject* msObjectStr(MsState* L, struct MsObject* value) {
  struct MsException* exception = msExceptionFromObject(L, value);
  if (exception != NULL && msMagicFind(L, value, MS_MAGIC_STR) == NULL
      && msMagicFind(L, value, MS_MAGIC_REPR) == NULL) {
    return msExceptionStr(L, exception);
  }
  return (struct MsObject*)msBuiltinStringValue(L, value, false);
}

struct MsObject* msObjectRepr(MsState* L, struct MsObject* value) {
  return (struct MsObject*)msBuiltinStringValue(L, value, true);
}

static bool msBuiltinWriteStdout(const char* data, size_t len) {
  return fwrite(data, 1, len, stdout) == len;
}

static bool msBuiltinPrintValue(MsState* L, struct MsObject* value) {
  struct MsObject* text = msObjectStr(L, value);
  if (text == NULL) {
    return false;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, text) != MS_OK) {
    return false;
  }
  const struct MsString* string = (const struct MsString*)text;
  bool written = msStringByteLen(string) == 0
      || msBuiltinWriteStdout(msStringData(string), msStringByteLen(string));
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
  return written;
}

enum MsBuiltinPrintOption {
  MS_BUILTIN_PRINT_OPTION_UNKNOWN = -1,
  MS_BUILTIN_PRINT_SEP,
  MS_BUILTIN_PRINT_END,
  MS_BUILTIN_PRINT_FILE,
  MS_BUILTIN_PRINT_FLUSH,
  MS_BUILTIN_PRINT_OPTION_COUNT
};

struct MsBuiltinPrintOptions {
  const char* sep;
  size_t sepLen;
  const char* end;
  size_t endLen;
  bool flush;
};

static bool msBuiltinStringIs(const struct MsString* string, const char* text) {
  size_t len = strlen(text);
  return msStringByteLen(string) == len && memcmp(msStringData(string), text, len) == 0;
}

static enum MsBuiltinPrintOption msBuiltinPrintOption(const struct MsString* name) {
  if (msBuiltinStringIs(name, "sep")) {
    return MS_BUILTIN_PRINT_SEP;
  }
  if (msBuiltinStringIs(name, "end")) {
    return MS_BUILTIN_PRINT_END;
  }
  if (msBuiltinStringIs(name, "file")) {
    return MS_BUILTIN_PRINT_FILE;
  }
  if (msBuiltinStringIs(name, "flush")) {
    return MS_BUILTIN_PRINT_FLUSH;
  }
  return MS_BUILTIN_PRINT_OPTION_UNKNOWN;
}

static bool msBuiltinParsePrintOptions(MsState* L, int64_t argc, struct MsObject** argv,
    struct MsBuiltinPrintOptions* options, int64_t* valueCount) {
  *options = (struct MsBuiltinPrintOptions){
    .sep = " ",
    .sepLen = 1,
    .end = "\n",
    .endLen = 1,
    .flush = false,
  };
  int64_t keywordCount = L->cKeywordCount;
  if (argc < 0 || keywordCount < 0 || keywordCount > argc / 2) {
    msRaiseRuntimeError(L, "print() invalid C keyword argument count");
    return false;
  }
  *valueCount = argc - 2 * keywordCount;
  bool seen[MS_BUILTIN_PRINT_OPTION_COUNT] = {false};
  for (int64_t i = 0; i < keywordCount; ++i) {
    struct MsObject* nameObject = argv[*valueCount + 2 * i];
    if (msObjectTag(nameObject) != MS_TYPE_STRING) {
      msRaiseRuntimeError(L, "print() C keyword name must be str");
      return false;
    }
    const struct MsString* name = (const struct MsString*)nameObject;
    enum MsBuiltinPrintOption option = msBuiltinPrintOption(name);
    if (option == MS_BUILTIN_PRINT_OPTION_UNKNOWN) {
      msRaiseTypeError(L, "print() got an unexpected keyword argument '%s'", msStringData(name));
      return false;
    }
    if (seen[option]) {
      msRaiseTypeError(L, "print() got multiple values for argument '%s'", msStringData(name));
      return false;
    }
    seen[option] = true;
    struct MsObject* value = argv[*valueCount + 2 * i + 1];
    if (option == MS_BUILTIN_PRINT_SEP || option == MS_BUILTIN_PRINT_END) {
      if (msObjectTag(value) != MS_TYPE_STRING) {
        msRaiseTypeError(L, "print() %s must be str", msStringData(name));
        return false;
      }
      const struct MsString* string = (const struct MsString*)value;
      if (option == MS_BUILTIN_PRINT_SEP) {
        options->sep = msStringData(string);
        options->sepLen = msStringByteLen(string);
      } else {
        options->end = msStringData(string);
        options->endLen = msStringByteLen(string);
      }
    } else if (option == MS_BUILTIN_PRINT_FILE) {
      if (msObjectTag(value) != MS_TYPE_NIL) {
        msRaiseTypeError(L, "print() file must be nil");
        return false;
      }
    } else {
      bool flush = false;
      if (msObjectTruthy(L, value, &flush) != MS_OK) {
        return false;
      }
      options->flush = flush;
    }
  }
  return true;
}

static struct MsObject* msBuiltinPrint(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsBuiltinPrintOptions options;
  int64_t valueCount = 0;
  if (!msBuiltinParsePrintOptions(L, argc, argv, &options, &valueCount)) {
    return NULL;
  }
  for (int64_t i = 0; i < valueCount; ++i) {
    if ((i > 0 && !msBuiltinWriteStdout(options.sep, options.sepLen))
        || !msBuiltinPrintValue(L, argv[i])) {
      if (L->errorResult == MS_OK) {
        msRaiseRuntimeError(L, "failed to write to stdout");
      }
      return NULL;
    }
  }
  if (!msBuiltinWriteStdout(options.end, options.endLen)
      || (options.flush && fflush(stdout) == EOF)) {
    msRaiseRuntimeError(L, "failed to write to stdout");
    return NULL;
  }
  return msNewNil(L);
}

static bool msBuiltinCheckArgc(MsState* L, const char* name, int64_t argc, int64_t min, int64_t max) {
  if (argc >= min && (max < 0 || argc <= max)) {
    return true;
  }
  if (argc < min) {
    msRaiseTypeError(L, "%s() takes at least %lld argument(s)", name, (long long)min);
  } else {
    msRaiseTypeError(L, "%s() takes at most %lld argument(s)", name, (long long)max);
  }
  return false;
}

static struct MsObject* msBuiltinAssert(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "assert", argc, 1, 2)) {
    return NULL;
  }
  bool truthy = false;
  if (msObjectTruthy(L, argv[0], &truthy) != MS_OK) {
    return NULL;
  }
  if (truthy) {
    return msNewNil(L);
  }
  if (argc == 1) {
    msRaiseAssertionError(L, "assertion failed");
    return NULL;
  }
  if (msObjectTag(argv[1]) == MS_TYPE_STRING) {
    struct MsString* message = (struct MsString*)argv[1];
    msRaiseAssertionError(L, "%s", msStringData(message));
    return NULL;
  }
  struct MsString* message = (struct MsString*)msObjectStr(L, argv[1]);
  if (message != NULL) {
    msRaiseAssertionError(L, "%s", msStringData(message));
  }
  return NULL;
}

static struct MsObject* msBuiltinLen(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "len", argc, 1, 1)) {
    return NULL;
  }
  int64_t magicLength = -1;
  if (msObjectLength(L, argv[0], &magicLength) != MS_OK) {
    return NULL;
  }
  if (magicLength >= 0) {
    return msNewInt(L, magicLength);
  }
  int64_t length = 0;
  switch (msObjectTag(argv[0])) {
    case MS_TYPE_STRING: {
      const struct MsString* string = (const struct MsString*)argv[0];
      const unsigned char* data = (const unsigned char*)msStringData(string);
      for (size_t i = 0; i < msStringByteLen(string); ++i) {
        if ((data[i] & 0xC0) != 0x80) {
          ++length;
        }
      }
      break;
    }
    case MS_TYPE_LIST:
      length = msListLen((const struct MsList*)argv[0]);
      break;
    case MS_TYPE_DICT:
      length = msDictLen((const struct MsDict*)argv[0]);
      break;
    case MS_TYPE_RANGE:
      length = msRangeLen((const struct MsRange*)argv[0]);
      break;
    default: {
      const struct MsString* name = msHeapType(&L->heap, msObjectTag(argv[0]))->name;
      msRaiseTypeError(L, "object of type '%s' has no len()", msStringData(name));
      return NULL;
    }
  }
  return msNewInt(L, length);
}

static struct MsObject* msBuiltinRange(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "range", argc, 1, 3)) {
    return NULL;
  }
  int64_t parts[3] = {0, 0, 1};
  for (int64_t i = 0; i < argc; ++i) {
    if (msObjectTag(argv[i]) != MS_TYPE_INT) {
      msRaiseTypeError(L, "range() arguments must be int");
      return NULL;
    }
    if (!msIntToInt64Checked(argv[i], &parts[i])) {
      msRaiseRuntimeError(L, "OverflowError: range() argument does not fit int64");
      return NULL;
    }
  }
  int64_t start = argc >= 2 ? parts[0] : 0;
  int64_t stop = argc >= 2 ? parts[1] : parts[0];
  int64_t step = parts[2];
  if (step == 0) {
    msRaiseValueError(L, "range() step must not be zero");
    return NULL;
  }
  return msRangeNew(L, start, stop, step);
}

static struct MsObject* msBuiltinIter(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "iter", argc, 1, 1)) {
    return NULL;
  }
  struct MsObject* iterator = NULL;
  return msIterGetIter(L, argv[0], &iterator) == MS_OK ? iterator : NULL;
}

static struct MsObject* msBuiltinNext(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "next", argc, 1, 2)) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, argv[0]);
  struct MsObject* value = NULL;
  bool hasValue = false;
  if (result == MS_OK) {
    result = msIterNext(L, argv[0], &value, &hasValue);
  }
  if (result == MS_OK) {
    result = msVmRootPush(L, value);
  }
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
  if (result != MS_OK) {
    return NULL;
  }
  if (hasValue) {
    return value;
  }
  if (argc == 2) {
    return argv[1];
  }
  msRaiseRuntimeError(L, "StopIteration: iterator exhausted");
  return NULL;
}

static struct MsObject* msBuiltinType(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "type", argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) == MS_TYPE_INSTANCE) {
    return (struct MsObject*)((struct MsInstance*)argv[0])->klass;
  }
  return (struct MsObject*)argv[0]->header.type;
}

static struct MsObject* msBuiltinIsInstance(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "isinstance", argc, 2, 2)) {
    return NULL;
  }
  if (msObjectTag(argv[1]) != MS_TYPE_CLASS) {
    msRaiseTypeError(L, "isinstance() second argument must be a class");
    return NULL;
  }
  return msNewBool(L, msClassIsInstance(L, argv[0], argv[1]));
}

static struct MsObject* msBuiltinIsSubclass(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "issubclass", argc, 2, 2)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) != MS_TYPE_CLASS || msObjectTag(argv[1]) != MS_TYPE_CLASS) {
    msRaiseTypeError(L, "issubclass() arguments must be classes");
    return NULL;
  }
  return msNewBool(L, msClassIsSubclass(argv[0], argv[1]));
}

static struct MsString* msBuiltinAttrName(MsState* L, struct MsObject* value) {
  if (msObjectTag(value) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "attribute name must be str");
    return NULL;
  }
  return (struct MsString*)value;
}

static struct MsObject* msBuiltinHasAttr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "hasattr", argc, 2, 2)) {
    return NULL;
  }
  struct MsString* name = msBuiltinAttrName(L, argv[1]);
  if (name == NULL) {
    return NULL;
  }
  return msNewBool(L, msObjHasAttr(L, argv[0], name));
}

static struct MsObject* msBuiltinGetAttr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "getattr", argc, 2, 3)) {
    return NULL;
  }
  struct MsString* name = msBuiltinAttrName(L, argv[1]);
  if (name == NULL) {
    return NULL;
  }
  if (argc == 3 && !msObjHasAttr(L, argv[0], name)) {
    return argv[2];
  }
  return msObjGetAttr(L, argv[0], name);
}

static struct MsObject* msBuiltinSetAttr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "setattr", argc, 3, 3)) {
    return NULL;
  }
  struct MsString* name = msBuiltinAttrName(L, argv[1]);
  if (name == NULL || msObjSetAttr(L, argv[0], name, argv[2]) != MS_OK) {
    return NULL;
  }
  return msNewNil(L);
}

static struct MsObject* msBuiltinDelAttr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "delattr", argc, 2, 2)) {
    return NULL;
  }
  struct MsString* name = msBuiltinAttrName(L, argv[1]);
  if (name == NULL || msObjDelAttr(L, argv[0], name) != MS_OK) {
    return NULL;
  }
  return msNewNil(L);
}

static struct MsObject* msBuiltinBool(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "bool", argc, 1, 1)) {
    return NULL;
  }
  bool truthy = false;
  if (msObjectTruthy(L, argv[0], &truthy) != MS_OK) {
    return NULL;
  }
  return msNewBool(L, truthy);
}

static char* msBuiltinCopyString(MsState* L, const struct MsString* string) {
  size_t len = msStringByteLen(string);
  if (len == SIZE_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  char* text = (char*)msAlloc(len + 1);
  if (text == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  memcpy(text, msStringData(string), len);
  text[len] = '\0';
  return text;
}

static struct MsObject* msBuiltinInt(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "int", argc, 1, 2)) {
    return NULL;
  }
  int64_t base = 10;
  if (argc == 2) {
    if (msObjectTag(argv[0]) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "int() can't convert non-string with explicit base");
      return NULL;
    }
    if (msObjectTag(argv[1]) != MS_TYPE_INT) {
      msRaiseTypeError(L, "int() base must be int");
      return NULL;
    }
    if (!msIntToInt64Checked(argv[1], &base)) {
      msRaiseValueError(L, "int() base must fit int64");
      return NULL;
    }
    if (base < 2 || base > 36) {
      msRaiseValueError(L, "int() base must be between 2 and 36");
      return NULL;
    }
  }
  if (msObjectTag(argv[0]) == MS_TYPE_INSTANCE) {
    struct MsObject* converted = NULL;
    if (msMagicCall(L, argv[0], MS_MAGIC_INT, 0, NULL, &converted) != MS_OK) {
      return NULL;
    }
    if (converted != NULL) {
      if (msObjectTag(converted) != MS_TYPE_INT) {
        msRaiseTypeError(L, "__int__() must return int");
        return NULL;
      }
      return converted;
    }
  }
  switch (msObjectTag(argv[0])) {
    case MS_TYPE_INT:
      return argv[0];
    case MS_TYPE_BOOL:
      return msNewInt(L, msBoolValue(argv[0]) ? 1 : 0);
    case MS_TYPE_FLOAT: {
      struct MsObject* converted = NULL;
      return msIntFromDouble(L, msFloatValue(argv[0]), &converted) == MS_OK ? converted : NULL;
    }
    case MS_TYPE_STRING:
      break;
    default:
      msRaiseTypeError(L, "int() argument must be str, int, float, or bool, not '%s'",
          msTypeTagName(msObjectTag(argv[0])));
      return NULL;
  }
  const struct MsString* string = (const struct MsString*)argv[0];
  char* text = msBuiltinCopyString(L, string);
  if (text == NULL) {
    return NULL;
  }
  char* digits = text;
  if (*digits == '+') {
    ++digits;
  }
  bool negative = *digits == '-';
  if (negative) {
    ++digits;
  }
  if (base == 16 && digits[0] == '0' && (digits[1] == 'x' || digits[1] == 'X')) {
    digits += 2;
  }
  size_t digitsLen = strlen(digits);
  for (size_t i = 0; i < digitsLen; ++i) {
    char digit = digits[i];
    int value = digit >= '0' && digit <= '9' ? digit - '0'
        : digit >= 'a' && digit <= 'z' ? digit - 'a' + 10
        : digit >= 'A' && digit <= 'Z' ? digit - 'A' + 10 : -1;
    if (value < 0 || value >= base) {
      msRaiseValueError(L, "invalid literal for int()");
      msFree(text);
      return NULL;
    }
  }
  struct MsObject* value = NULL;
  MsResult result = digitsLen == 0 ? MS_ERROR_RUNTIME
      : msBigintParseDigits(L, digits, digitsLen, (int)base, negative, &value);
  if (digitsLen == 0) {
    msRaiseValueError(L, "invalid literal for int()");
  }
  msFree(text);
  return result == MS_OK ? value : NULL;
}

static struct MsObject* msBuiltinFloat(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "float", argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) == MS_TYPE_INSTANCE) {
    struct MsObject* converted = NULL;
    if (msMagicCall(L, argv[0], MS_MAGIC_FLOAT, 0, NULL, &converted) != MS_OK) {
      return NULL;
    }
    if (converted != NULL) {
      if (msObjectTag(converted) != MS_TYPE_FLOAT) {
        msRaiseTypeError(L, "__float__() must return float");
        return NULL;
      }
      return converted;
    }
  }
  switch (msObjectTag(argv[0])) {
    case MS_TYPE_FLOAT:
      return argv[0];
    case MS_TYPE_INT: {
      bool overflow = false;
      return msNewFloat(L, msIntToDouble(argv[0], &overflow));
    }
    case MS_TYPE_BOOL:
      return msNewFloat(L, msBoolValue(argv[0]) ? 1.0 : 0.0);
    case MS_TYPE_STRING:
      break;
    default:
      msRaiseTypeError(L, "float() argument must be str, int, float, or bool, not '%s'",
          msTypeTagName(msObjectTag(argv[0])));
      return NULL;
  }
  const struct MsString* string = (const struct MsString*)argv[0];
  size_t len = msStringByteLen(string);
  char* text = msBuiltinCopyString(L, string);
  if (text == NULL) {
    return NULL;
  }
  const char* number = text;
  while (*number == ' ' || (*number >= '\t' && *number <= '\r')) {
    ++number;
  }
  if (*number == '+' || *number == '-') {
    ++number;
  }
  bool isHexFloat = number[0] == '0' && (number[1] == 'x' || number[1] == 'X');
  char* end = NULL;
  errno = 0;
  double value = strtod(text, &end);
  bool isOverflow = errno == ERANGE;
  bool isValid = !isHexFloat && end != text && *end == '\0' && (size_t)(end - text) == len;
  msFree(text);
  if (isOverflow) {
    msRaiseValueError(L, "float() overflow");
    return NULL;
  }
  if (!isValid) {
    msRaiseValueError(L, "invalid literal for float()");
    return NULL;
  }
  return msNewFloat(L, value);
}

static struct MsObject* msBuiltinStr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "str", argc, 1, 1)) {
    return NULL;
  }
  return msObjectStr(L, argv[0]);
}

static struct MsObject* msBuiltinRepr(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "repr", argc, 1, 1)) {
    return NULL;
  }
  return msObjectRepr(L, argv[0]);
}

static struct MsObject* msBuiltinBaseString(MsState* L, int64_t argc, struct MsObject** argv,
    int base, const char* name, const char* prefix) {
  if (!msBuiltinCheckArgc(L, name, argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "%s() argument must be int", name);
    return NULL;
  }
  struct MsStrBuf digits;
  msStrBufInit(&digits);
  MsResult result = msBigintFormat(argv[0], base, &digits);
  if (result != MS_OK) {
    msStrBufFree(&digits);
    if (result == MS_ERROR_OOM) {
      msStateSetOom(L);
    }
    return NULL;
  }
  struct MsStrBuf text;
  msStrBufInit(&text);
  size_t offset = digits.len > 0 && digits.data[0] == '-' ? 1 : 0;
  bool success = (offset == 0 || msBuiltinBufferAppend(L, &text, "-", 1))
      && msBuiltinBufferAppend(L, &text, prefix, 2)
      && msBuiltinBufferAppend(L, &text, digits.data + offset, digits.len - offset);
  msStrBufFree(&digits);
  if (!success) {
    msStrBufFree(&text);
    return NULL;
  }
  return (struct MsObject*)msBuiltinBufferFinish(L, &text);
}

static struct MsObject* msBuiltinHex(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinBaseString(L, argc, argv, 16, "hex", "0x");
}

static struct MsObject* msBuiltinOct(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinBaseString(L, argc, argv, 8, "oct", "0o");
}

static struct MsObject* msBuiltinBin(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinBaseString(L, argc, argv, 2, "bin", "0b");
}

static struct MsObject* msBuiltinHash(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "hash", argc, 1, 1)) {
    return NULL;
  }
  uint32_t hash = 0;
  if (msObjectHashValue(L, argv[0], &hash) != MS_OK) {
    return NULL;
  }
  return msNewInt(L, (int64_t)hash);
}

static struct MsObject* msBuiltinCallable(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "callable", argc, 1, 1)) {
    return NULL;
  }
  MsObjTag tag = msObjectTag(argv[0]);
  bool callable = msFunctionIsCallable(argv[0]) || tag == MS_TYPE_BOUND_METHOD
      || msCTypeFromObject(L, argv[0]) != NULL || msClassIsUserDefined(L, argv[0])
      || (tag == MS_TYPE_INSTANCE && msMagicFind(L, argv[0], MS_MAGIC_CALL) != NULL);
  return msNewBool(L, callable);
}

static struct MsObject* msBuiltinPow(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "pow", argc, 2, 2)) {
    return NULL;
  }
  return msVmBinaryOp(L, MS_OP_POW, argv[0], argv[1]);
}

static struct MsObject* msBuiltinAbs(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "abs", argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) == MS_TYPE_INT) {
    return msIntAbs(L, argv[0]);
  }
  if (msObjectTag(argv[0]) == MS_TYPE_FLOAT) {
    return msNewFloat(L, fabs(msFloatValue(argv[0])));
  }
  msRaiseTypeError(L, "abs() argument must be int or float");
  return NULL;
}

static bool msBuiltinCompare(MsState* L, const char* name, const struct MsObject* lhs,
    const struct MsObject* rhs, int* order) {
  if (!msObjectCompare(lhs, rhs, order)) {
    msRaiseTypeError(L, "%s() cannot compare values", name);
    return false;
  }
  return true;
}

static struct MsObject* msBuiltinMinMax(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool wantMax) {
  if (argc == 0) {
    msRaiseValueError(L, "%s() arg is an empty sequence", name);
    return NULL;
  }
  struct MsObject** candidates = argv;
  int64_t count = argc;
  if (argc == 1 && msObjectTag(argv[0]) == MS_TYPE_LIST) {
    const struct MsList* list = (const struct MsList*)argv[0];
    candidates = list->items;
    count = msListLen(list);
    if (count == 0) {
      msRaiseValueError(L, "%s() arg is an empty sequence", name);
      return NULL;
    }
  }
  struct MsObject* winner = candidates[0];
  for (int64_t i = 1; i < count; ++i) {
    int order = 0;
    if (!msBuiltinCompare(L, name, winner, candidates[i], &order)) {
      return NULL;
    }
    if (order != 2 && ((wantMax && order < 0) || (!wantMax && order > 0))) {
      winner = candidates[i];
    }
  }
  return winner;
}

static struct MsObject* msBuiltinMin(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinMinMax(L, argc, argv, "min", false);
}

static struct MsObject* msBuiltinMax(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinMinMax(L, argc, argv, "max", true);
}

static int64_t msBuiltinPositionalCount(MsState* L, const char* name, int64_t argc) {
  int64_t keywordCount = L->cKeywordCount;
  if (argc < 0 || keywordCount < 0 || keywordCount > argc / 2) {
    msRaiseRuntimeError(L, "%s() invalid C keyword argument count", name);
    return -1;
  }
  return argc - 2 * keywordCount;
}

static bool msBuiltinRejectKeywords(MsState* L, const char* name) {
  if (L->cKeywordCount == 0) {
    return true;
  }
  msRaiseTypeError(L, "%s() accepts positional arguments only", name);
  return false;
}

static bool msBuiltinCallableValue(MsState* L, struct MsObject* value) {
  MsObjTag tag = msObjectTag(value);
  return msFunctionIsCallable(value) || tag == MS_TYPE_BOUND_METHOD
      || msCTypeFromObject(L, value) != NULL || msClassIsUserDefined(L, value)
      || (tag == MS_TYPE_INSTANCE && msMagicFind(L, value, MS_MAGIC_CALL) != NULL);
}

static MsResult msBuiltinCallUnary(MsState* L, struct MsObject* callable, struct MsObject* value,
    struct MsObject** out) {
  struct MsObject* positional[1] = {value};
  struct MsCallArgs args = {.pos = positional, .posLen = 1};
  return msVmCallObject(L, &L->main, callable, &args, out);
}

static void msBuiltinRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static struct MsObject* msBuiltinEnumerate(MsState* L, int64_t argc, struct MsObject** argv) {
  int64_t positional = msBuiltinPositionalCount(L, "enumerate", argc);
  if (positional < 0 || !msBuiltinCheckArgc(L, "enumerate", positional, 1, 2)) {
    return NULL;
  }
  struct MsObject* startObject = positional == 2 ? argv[1] : NULL;
  for (int64_t i = positional; i < argc; i += 2) {
    struct MsObject* nameObject = argv[i];
    if (msObjectTag(nameObject) != MS_TYPE_STRING
        || !msBuiltinStringIs((const struct MsString*)nameObject, "start")) {
      msRaiseTypeError(L, "enumerate() got an unexpected keyword argument");
      return NULL;
    }
    if (startObject != NULL) {
      msRaiseTypeError(L, "enumerate() got multiple values for argument 'start'");
      return NULL;
    }
    startObject = argv[i + 1];
  }
  int64_t start = 0;
  if (startObject != NULL) {
    if (msObjectTag(startObject) != MS_TYPE_INT) {
      msRaiseTypeError(L, "enumerate() start must be int");
      return NULL;
    }
    if (!msIntToInt64Checked(startObject, &start)) {
      msRaiseRuntimeError(L, "OverflowError: enumerate() start does not fit int64");
      return NULL;
    }
  }
  struct MsObject* inner = NULL;
  if (msIterGetIter(L, argv[0], &inner) != MS_OK) {
    return NULL;
  }
  struct MsObject* iterator = msIterNew(L, MS_ITER_ENUMERATE, inner);
  if (iterator != NULL) {
    ((struct MsIterator*)iterator)->cursor = start;
  }
  return iterator;
}

static struct MsObject* msBuiltinZip(MsState* L, int64_t argc, struct MsObject** argv) {
  int64_t positional = msBuiltinPositionalCount(L, "zip", argc);
  if (positional < 0 || !msBuiltinRejectKeywords(L, "zip")) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* iterators = msNewList(L, positional);
  MsResult result = iterators == NULL ? MS_ERROR_OOM : msVmRootPush(L, iterators);
  for (int64_t i = 0; result == MS_OK && i < positional; ++i) {
    struct MsObject* inner = NULL;
    result = msIterGetIter(L, argv[i], &inner);
    if (result == MS_OK) {
      result = msVmRootPush(L, inner);
    }
    if (result == MS_OK) {
      result = msListAppendValue(L, (struct MsList*)iterators, inner);
      msVmRootPop(L);
    }
  }
  struct MsObject* iterator = result == MS_OK ? msIterNew(L, MS_ITER_ZIP, iterators) : NULL;
  msBuiltinRestoreRoots(L, rootDepth);
  return iterator;
}

static struct MsObject* msBuiltinMapFilter(MsState* L, int64_t argc, struct MsObject** argv,
    bool isFilter) {
  const char* name = isFilter ? "filter" : "map";
  int64_t positional = msBuiltinPositionalCount(L, name, argc);
  if (positional < 0 || !msBuiltinRejectKeywords(L, name)
      || !msBuiltinCheckArgc(L, name, positional, 2, 2)) {
    return NULL;
  }
  if (isFilter && msObjectTag(argv[0]) == MS_TYPE_NIL) {
    // A nil predicate selects the native truthiness path.
  } else if (!msBuiltinCallableValue(L, argv[0])) {
    msRaiseTypeError(L, "%s() first argument must be callable", name);
    return NULL;
  }
  struct MsObject* inner = NULL;
  if (msIterGetIter(L, argv[1], &inner) != MS_OK) {
    return NULL;
  }
  struct MsObject* iterator = msIterNew(L, isFilter ? MS_ITER_FILTER : MS_ITER_MAP, inner);
  if (iterator != NULL) {
    ((struct MsIterator*)iterator)->aux = argv[0];
  }
  return iterator;
}

static struct MsObject* msBuiltinMap(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinMapFilter(L, argc, argv, false);
}

static struct MsObject* msBuiltinFilter(MsState* L, int64_t argc, struct MsObject** argv) {
  return msBuiltinMapFilter(L, argc, argv, true);
}

static struct MsObject* msBuiltinReversed(MsState* L, int64_t argc, struct MsObject** argv) {
  int64_t positional = msBuiltinPositionalCount(L, "reversed", argc);
  if (positional < 0 || !msBuiltinRejectKeywords(L, "reversed")
      || !msBuiltinCheckArgc(L, "reversed", positional, 1, 1)) {
    return NULL;
  }
  MsObjTag tag = msObjectTag(argv[0]);
  if (tag != MS_TYPE_LIST && tag != MS_TYPE_STRING && tag != MS_TYPE_RANGE) {
    msRaiseTypeError(L, "reversed() requires a list, str, or range");
    return NULL;
  }
  struct MsObject* iterator = msIterNew(L, MS_ITER_REVERSED, argv[0]);
  if (iterator == NULL) {
    return NULL;
  }
  struct MsIterator* reversed = (struct MsIterator*)iterator;
  if (tag == MS_TYPE_LIST) {
    reversed->cursor = msListLen((struct MsList*)argv[0]) - 1;
  } else if (tag == MS_TYPE_STRING) {
    reversed->cursor = (int64_t)msStringByteLen((struct MsString*)argv[0]);
  } else {
    reversed->cursor = msRangeLen((struct MsRange*)argv[0]) - 1;
  }
  return iterator;
}

static struct MsObject* msBuiltinPair(MsState* L, struct MsObject* first, struct MsObject* second) {
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, first);
  if (result == MS_OK) {
    result = msVmRootPush(L, second);
  }
  struct MsObject* pair = result == MS_OK ? msNewList(L, 2) : NULL;
  if (result == MS_OK && pair == NULL) {
    result = MS_ERROR_OOM;
  }
  if (result == MS_OK) {
    result = msVmRootPush(L, pair);
  }
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)pair, first);
  }
  if (result == MS_OK) {
    result = msListAppendValue(L, (struct MsList*)pair, second);
  }
  msBuiltinRestoreRoots(L, rootDepth);
  return result == MS_OK ? pair : NULL;
}

static struct MsObject* msBuiltinCollect(MsState* L, struct MsObject* iterable) {
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* items = msNewList(L, 0);
  MsResult result = items == NULL ? MS_ERROR_OOM : msVmRootPush(L, items);
  struct MsObject* iterator = NULL;
  if (result == MS_OK) {
    result = msIterGetIter(L, iterable, &iterator);
  }
  if (result == MS_OK) {
    result = msVmRootPush(L, iterator);
  }
  while (result == MS_OK) {
    struct MsObject* value = NULL;
    bool hasValue = false;
    result = msIterNext(L, iterator, &value, &hasValue);
    if (result != MS_OK || !hasValue) {
      break;
    }
    result = msVmRootPush(L, value);
    if (result == MS_OK) {
      result = msListAppendValue(L, (struct MsList*)items, value);
      msVmRootPop(L);
    }
  }
  msBuiltinRestoreRoots(L, rootDepth);
  return result == MS_OK ? items : NULL;
}

static struct MsObject* msBuiltinSortKey(struct MsObject* item, bool keyed) {
  return keyed ? ((struct MsList*)item)->items[0] : item;
}

static bool msBuiltinMergeSort(MsState* L, struct MsObject** array, struct MsObject** work,
    size_t count, bool keyed, bool reverse) {
  for (size_t width = 1; width < count;) {
    for (size_t left = 0; left < count;) {
      size_t middle = left + width < count ? left + width : count;
      size_t right = middle + width < count ? middle + width : count;
      size_t first = left;
      size_t second = middle;
      size_t output = left;
      while (first < middle && second < right) {
        int order = 0;
        if (!msObjectCompare(msBuiltinSortKey(array[first], keyed),
            msBuiltinSortKey(array[second], keyed), &order)) {
          msRaiseTypeError(L, "sorted() cannot compare values");
          return false;
        }
        bool takeRight = reverse ? order < 0 : order > 0;
        work[output++] = takeRight ? array[second++] : array[first++];
      }
      while (first < middle) {
        work[output++] = array[first++];
      }
      while (second < right) {
        work[output++] = array[second++];
      }
      left = right;
    }
    memcpy(array, work, count * sizeof(*array));
    if (width > count / 2) {
      break;
    }
    width *= 2;
  }
  return true;
}

static struct MsObject* msBuiltinSorted(MsState* L, int64_t argc, struct MsObject** argv) {
  int64_t positional = msBuiltinPositionalCount(L, "sorted", argc);
  if (positional < 0 || !msBuiltinCheckArgc(L, "sorted", positional, 1, 3)) {
    return NULL;
  }
  struct MsObject* key = positional >= 2 ? argv[1] : msNewNil(L);
  bool keyProvided = positional >= 2;
  struct MsObject* reverseObject = positional >= 3 ? argv[2] : NULL;
  for (int64_t i = positional; i < argc; i += 2) {
    struct MsObject* nameObject = argv[i];
    if (msObjectTag(nameObject) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "sorted() keyword name must be str");
      return NULL;
    }
    const struct MsString* name = (const struct MsString*)nameObject;
    if (msBuiltinStringIs(name, "key")) {
      if (keyProvided) {
        msRaiseTypeError(L, "sorted() got multiple values for argument 'key'");
        return NULL;
      }
      keyProvided = true;
      key = argv[i + 1];
    } else if (msBuiltinStringIs(name, "reverse")) {
      if (reverseObject != NULL) {
        msRaiseTypeError(L, "sorted() got multiple values for argument 'reverse'");
        return NULL;
      }
      reverseObject = argv[i + 1];
    } else {
      msRaiseTypeError(L, "sorted() got an unexpected keyword argument '%s'", msStringData(name));
      return NULL;
    }
  }
  bool reverse = false;
  if (reverseObject != NULL && msObjectTruthy(L, reverseObject, &reverse) != MS_OK) {
    return NULL;
  }
  bool keyed = msObjectTag(key) != MS_TYPE_NIL;
  if (keyed && !msBuiltinCallableValue(L, key)) {
    msRaiseTypeError(L, "sorted() key must be callable or nil");
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* sourceItems = msBuiltinCollect(L, argv[0]);
  MsResult result = sourceItems == NULL ? msStateErrorResult(L) : msVmRootPush(L, sourceItems);
  struct MsObject* items = sourceItems;
  if (result == MS_OK && keyed) {
    int64_t sourceLen = msListLen((struct MsList*)sourceItems);
    struct MsObject* decorated = msNewList(L, sourceLen);
    result = decorated == NULL ? MS_ERROR_OOM : msVmRootPush(L, decorated);
    for (int64_t i = 0; result == MS_OK && i < sourceLen; ++i) {
      size_t itemRootDepth = L->gc.rootCount;
      struct MsObject* value = ((struct MsList*)sourceItems)->items[i];
      struct MsObject* keyValue = NULL;
      result = msBuiltinCallUnary(L, key, value, &keyValue);
      if (result == MS_OK) {
        result = msVmRootPush(L, keyValue);
      }
      struct MsObject* pair = result == MS_OK ? msBuiltinPair(L, keyValue, value) : NULL;
      if (result == MS_OK && pair == NULL) {
        result = msStateErrorResult(L);
      }
      if (result == MS_OK) {
        result = msVmRootPush(L, pair);
      }
      if (result == MS_OK) {
        result = msListAppendValue(L, (struct MsList*)decorated, pair);
      }
      msBuiltinRestoreRoots(L, itemRootDepth);
    }
    items = decorated;
  }
  size_t count = result == MS_OK ? (size_t)msListLen((struct MsList*)items) : 0;
  struct MsObject** array = NULL;
  struct MsObject** work = NULL;
  if (result == MS_OK && count > 1) {
    if (count > SIZE_MAX / sizeof(*array)) {
      msStateSetOom(L);
      result = MS_ERROR_OOM;
    } else {
      array = msAlloc(count * sizeof(*array));
      work = msAlloc(count * sizeof(*work));
      if (array == NULL || work == NULL) {
        msStateSetOom(L);
        result = MS_ERROR_OOM;
      }
    }
  }
  if (result == MS_OK && count > 1) {
    for (size_t i = 0; i < count; ++i) {
      array[i] = ((struct MsList*)items)->items[i];
    }
    if (!msBuiltinMergeSort(L, array, work, count, keyed, reverse)) {
      result = msStateErrorResult(L);
    }
  }
  if (result == MS_OK) {
    struct MsObject* sorted = msNewList(L, (int64_t)count);
    result = sorted == NULL ? MS_ERROR_OOM : msVmRootPush(L, sorted);
    for (size_t i = 0; result == MS_OK && i < count; ++i) {
      struct MsObject* item = count > 1 ? array[i] : ((struct MsList*)items)->items[i];
      struct MsObject* value = keyed ? ((struct MsList*)item)->items[1] : item;
      result = msListAppendValue(L, (struct MsList*)sorted, value);
    }
    items = sorted;
  }
  msFree(array);
  msFree(work);
  msBuiltinRestoreRoots(L, rootDepth);
  return result == MS_OK ? items : NULL;
}

static struct MsObject* msBuiltinDir(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "dir", argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) != MS_TYPE_MODULE) {
    msRaiseTypeError(L, "dir() currently requires a module");
    return NULL;
  }
  struct MsObject* result = msNewList(L, 0);
  if (result == NULL) {
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msGcRootPush(L, result) != MS_OK) {
    return NULL;
  }
  struct MsModule* module = (struct MsModule*)argv[0];
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  MsResult status = MS_OK;
  while (msDictNext(module->attrs, &cursor, &key, &value)) {
    status = msListAppendValue(L, (struct MsList*)result, key);
    if (status != MS_OK) {
      result = NULL;
      break;
    }
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}

struct MsBuiltinEntry {
  const char* name;
  MsCFunction func;
};

static const struct MsBuiltinEntry msBuiltinTable[] = {
  {"print", msBuiltinPrint},
  {"assert", msBuiltinAssert},
  {"len", msBuiltinLen},
  {"dir", msBuiltinDir},
  {"type", msBuiltinType},
  {"isinstance", msBuiltinIsInstance},
  {"issubclass", msBuiltinIsSubclass},
  {"hasattr", msBuiltinHasAttr},
  {"getattr", msBuiltinGetAttr},
  {"setattr", msBuiltinSetAttr},
  {"delattr", msBuiltinDelAttr},
  {"int", msBuiltinInt},
  {"float", msBuiltinFloat},
  {"bool", msBuiltinBool},
  {"str", msBuiltinStr},
  {"repr", msBuiltinRepr},
  {"hex", msBuiltinHex},
  {"oct", msBuiltinOct},
  {"bin", msBuiltinBin},
  {"hash", msBuiltinHash},
  {"callable", msBuiltinCallable},
  {"pow", msBuiltinPow},
  {"range", msBuiltinRange},
  {"iter", msBuiltinIter},
  {"next", msBuiltinNext},
  {"enumerate", msBuiltinEnumerate},
  {"zip", msBuiltinZip},
  {"map", msBuiltinMap},
  {"filter", msBuiltinFilter},
  {"sorted", msBuiltinSorted},
  {"reversed", msBuiltinReversed},
  {"abs", msBuiltinAbs},
  {"min", msBuiltinMin},
  {"max", msBuiltinMax},
};

static void msBuiltinRegister(MsState* L, const char* name, MsCFunction function) {
  struct MsString* nameString = msStringFromCStr(&L->heap, name);
  if (nameString == NULL) {
    msStateSetOom(L);
    return;
  }
  struct MsObject* object = msNewCFunction(L, nameString, function);
  if (object != NULL) {
    msStateSetGlobal(L, nameString, object);
  }
}

void msBuiltinRegisterAll(MsState* L) {
  for (size_t i = 0; i < MS_ARRAY_LEN(msBuiltinTable); ++i) {
    msBuiltinRegister(L, msBuiltinTable[i].name, msBuiltinTable[i].func);
    if (L->errorResult != MS_OK) {
      return;
    }
  }
}
