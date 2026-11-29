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
#include "object/ms_class.h"
#include "object/ms_ctype.h"
#include "object/ms_dict.h"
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
      char text[32];
      int len = snprintf(text, sizeof(text), "%lld", (long long)msIntWordValue(value));
      return msBuiltinBufferAppend(L, buffer, text, (size_t)len);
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
  for (int64_t i = 0; i < argc; ++i) {
    if (msObjectTag(argv[i]) != MS_TYPE_INT) {
      msRaiseTypeError(L, "range() arguments must be int");
      return NULL;
    }
  }
  int64_t start = 0;
  int64_t stop = msIntWordValue(argv[0]);
  int64_t step = 1;
  if (argc >= 2) {
    start = msIntWordValue(argv[0]);
    stop = msIntWordValue(argv[1]);
  }
  if (argc == 3) {
    step = msIntWordValue(argv[2]);
  }
  if (step == 0) {
    msRaiseValueError(L, "range() step must not be zero");
    return NULL;
  }
  uint64_t count = 0;
  if (step > 0 && start < stop) {
    uint64_t delta = (uint64_t)stop - (uint64_t)start;
    count = 1 + (delta - 1) / (uint64_t)step;
  } else if (step < 0 && start > stop) {
    uint64_t delta = (uint64_t)start - (uint64_t)stop;
    uint64_t distance = (uint64_t)(-(step + 1)) + 1;
    count = 1 + (delta - 1) / distance;
  }
  if (count > (uint64_t)INT64_MAX) {
    msRaiseValueError(L, "range() result has too many items");
    return NULL;
  }
  struct MsObject* list = msNewList(L, (int64_t)count);
  if (list == NULL) {
    return NULL;
  }
  if (msVmRootPush(L, list) != MS_OK) {
    return NULL;
  }
  int64_t value = start;
  for (uint64_t i = 0; i < count; ++i) {
    struct MsObject* item = msNewInt(L, value);
    if (item == NULL) {
      msVmRootPop(L);
      return NULL;
    }
    if (msListAppendValue(L, (struct MsList*)list, item) != MS_OK) {
      msVmRootPop(L);
      return NULL;
    }
    if (i + 1 < count) {
      value += step;
    }
  }
  msVmRootPop(L);
  return list;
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
  const struct MsObject* actualType = msObjectTag(argv[0]) == MS_TYPE_INSTANCE
      ? (const struct MsObject*)((struct MsInstance*)argv[0])->klass
      : (const struct MsObject*)argv[0]->header.type;
  return msNewBool(L, msClassIsSubclass(actualType, argv[1]));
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
    base = msIntWordValue(argv[1]);
    if (base != 2 && base != 8 && base != 10 && base != 16) {
      msRaiseValueError(L, "int() base must be 2, 8, 10, or 16");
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
      double value = msFloatValue(argv[0]);
      if (!isfinite(value) || value < -9223372036854775808.0 || value >= 9223372036854775808.0) {
        msRaiseValueError(L, "cannot convert float to int");
        return NULL;
      }
      return msNewInt(L, (int64_t)value);
    }
    case MS_TYPE_STRING:
      break;
    default:
      msRaiseTypeError(L, "int() argument must be str, int, float, or bool, not '%s'",
          msTypeTagName(msObjectTag(argv[0])));
      return NULL;
  }
  const struct MsString* string = (const struct MsString*)argv[0];
  size_t len = msStringByteLen(string);
  char* text = msBuiltinCopyString(L, string);
  if (text == NULL) {
    return NULL;
  }
  char* end = NULL;
  errno = 0;
  long long value = strtoll(text, &end, (int)base);
  bool isOverflow = errno == ERANGE || value < (long long)INT64_MIN || value > (long long)INT64_MAX;
  bool isValid = end != text && *end == '\0' && (size_t)(end - text) == len;
  msFree(text);
  if (isOverflow) {
    msRaiseValueError(L, "int() overflow");
    return NULL;
  }
  if (!isValid) {
    msRaiseValueError(L, "invalid literal for int()");
    return NULL;
  }
  return msNewInt(L, (int64_t)value);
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
    case MS_TYPE_INT:
      return msNewFloat(L, (double)msIntWordValue(argv[0]));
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
  return msObjectBinaryOp(L, MS_OP_POW, argv[0], argv[1]);
}

static struct MsObject* msBuiltinAbs(MsState* L, int64_t argc, struct MsObject** argv) {
  if (!msBuiltinCheckArgc(L, "abs", argc, 1, 1)) {
    return NULL;
  }
  if (msObjectTag(argv[0]) == MS_TYPE_INT) {
    int64_t value = msIntWordValue(argv[0]);
    if (value >= 0) {
      return argv[0];
    }
    if (value == INT64_MIN) {
      msRaiseValueError(L, "abs() overflow");
      return NULL;
    }
    return msNewInt(L, -value);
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
  {"hash", msBuiltinHash},
  {"callable", msBuiltinCallable},
  {"pow", msBuiltinPow},
  {"range", msBuiltinRange},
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
