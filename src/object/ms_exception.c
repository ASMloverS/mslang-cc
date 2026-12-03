#include "object/ms_exception.h"

#include <string.h>

#include "core/ms_common.h"
#include "object/ms_bigint.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

struct MsExceptionTypeDef {
  MsExceptionId id;
  const char* name;
  int parent;
};

static const struct MsExceptionTypeDef msExceptionTypeTable[] = {
  {MS_EXC_BASE_EXCEPTION, "BaseException", -1},
  {MS_EXC_SYSTEM_EXIT, "SystemExit", MS_EXC_BASE_EXCEPTION},
  {MS_EXC_KEYBOARD_INTERRUPT, "KeyboardInterrupt", MS_EXC_BASE_EXCEPTION},
  {MS_EXC_EXCEPTION, "Exception", MS_EXC_BASE_EXCEPTION},
  {MS_EXC_ARITHMETIC_ERROR, "ArithmeticError", MS_EXC_EXCEPTION},
  {MS_EXC_ZERO_DIVISION_ERROR, "ZeroDivisionError", MS_EXC_ARITHMETIC_ERROR},
  {MS_EXC_OVERFLOW_ERROR, "OverflowError", MS_EXC_ARITHMETIC_ERROR},
  {MS_EXC_ASSERTION_ERROR, "AssertionError", MS_EXC_EXCEPTION},
  {MS_EXC_ATTRIBUTE_ERROR, "AttributeError", MS_EXC_EXCEPTION},
  {MS_EXC_CHANNEL_CLOSED_ERROR, "ChannelClosedError", MS_EXC_EXCEPTION},
  {MS_EXC_EOF_ERROR, "EOFError", MS_EXC_EXCEPTION},
  {MS_EXC_IMPORT_ERROR, "ImportError", MS_EXC_EXCEPTION},
  {MS_EXC_LOOKUP_ERROR, "LookupError", MS_EXC_EXCEPTION},
  {MS_EXC_INDEX_ERROR, "IndexError", MS_EXC_LOOKUP_ERROR},
  {MS_EXC_KEY_ERROR, "KeyError", MS_EXC_LOOKUP_ERROR},
  {MS_EXC_NAME_ERROR, "NameError", MS_EXC_EXCEPTION},
  {MS_EXC_OS_ERROR, "OSError", MS_EXC_EXCEPTION},
  {MS_EXC_FILE_NOT_FOUND_ERROR, "FileNotFoundError", MS_EXC_OS_ERROR},
  {MS_EXC_PERMISSION_ERROR, "PermissionError", MS_EXC_OS_ERROR},
  {MS_EXC_TIMEOUT_ERROR, "TimeoutError", MS_EXC_OS_ERROR},
  {MS_EXC_RUNTIME_ERROR, "RuntimeError", MS_EXC_EXCEPTION},
  {MS_EXC_RECURSION_ERROR, "RecursionError", MS_EXC_RUNTIME_ERROR},
  {MS_EXC_NOT_IMPLEMENTED_ERROR, "NotImplementedError", MS_EXC_RUNTIME_ERROR},
  {MS_EXC_CANCELLED_ERROR, "CancelledError", MS_EXC_RUNTIME_ERROR},
  {MS_EXC_STOP_ITERATION, "StopIteration", MS_EXC_EXCEPTION},
  {MS_EXC_TYPE_ERROR, "TypeError", MS_EXC_EXCEPTION},
  {MS_EXC_VALUE_ERROR, "ValueError", MS_EXC_EXCEPTION},
  {MS_EXC_UNICODE_ERROR, "UnicodeError", MS_EXC_VALUE_ERROR},
};

_Static_assert(MS_ARRAY_LEN(msExceptionTypeTable) == MS_EXC_COUNT,
    "exception type table must define every id");

static bool msExceptionNameIs(const struct MsString* name, const char* text) {
  size_t len = strlen(text);
  return msStringByteLen(name) == len && memcmp(msStringData(name), text, len) == 0;
}

static bool msExceptionMessageValid(MsState* L, const struct MsClass* klass,
    const struct MsObject* message) {
  if (message == NULL || msObjectTag(message) == MS_TYPE_NIL
      || msObjectTag(message) == MS_TYPE_STRING) {
    return true;
  }
  return msObjectTag(message) == MS_TYPE_INT
      && msExceptionClassIsA(klass, msExceptionTypeOf(L, MS_EXC_SYSTEM_EXIT));
}

static void msExceptionTypeError(MsState* L, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "", NULL, fmt, args);
  va_end(args);
  if (msStateErrorResult(L) != MS_ERROR_RUNTIME) {
    return;
  }
  struct MsObject* message = L->error;
  struct MsObject* exception = msExceptionNew(L, msExceptionTypeOf(L, MS_EXC_TYPE_ERROR), message);
  if (exception != NULL) {
    L->error = exception;
  }
}

MsResult msExceptionInitTypes(MsState* L) {
  MS_ASSERT(L != NULL);
  msGcDisable(L);
  for (size_t i = 0; i < MS_ARRAY_LEN(msExceptionTypeTable); ++i) {
    const struct MsExceptionTypeDef* def = &msExceptionTypeTable[i];
    struct MsString* name = msStringFromCStr(&L->heap, def->name);
    if (name == NULL) {
      msStateSetOom(L);
      break;
    }
    struct MsClass* klass = (struct MsClass*)msNewClass(L, name);
    if (klass == NULL) {
      break;
    }
    if (def->parent < 0) {
      klass->type.flags |= MS_TYPE_FLAG_EXCEPTION;
    } else if (msClassSetBase(L, klass, &L->exceptionTypes[def->parent]->type) != MS_OK) {
      break;
    }
    L->exceptionTypes[def->id] = klass;
    if (msStateSetGlobal(L, name, (struct MsObject*)klass) != MS_OK) {
      break;
    }
  }
  msGcEnable(L);
  return msStateErrorResult(L);
}

struct MsClass* msExceptionTypeOf(MsState* L, MsExceptionId id) {
  if (L == NULL || id < 0 || id >= MS_EXC_COUNT) {
    return NULL;
  }
  return L->exceptionTypes[id];
}

bool msExceptionClassIsA(const struct MsClass* klass, const struct MsClass* parent) {
  if (klass == NULL || parent == NULL) {
    return false;
  }
  return msClassIsSubclass((const struct MsObject*)klass, (const struct MsObject*)parent);
}

bool msExceptionIsExceptionClass(MsState* L, const struct MsClass* klass) {
  return L != NULL && klass != NULL && msClassIsUserDefined(L, (const struct MsObject*)klass)
      && msExceptionClassIsA(klass, msExceptionTypeOf(L, MS_EXC_BASE_EXCEPTION));
}

struct MsException* msExceptionFromObject(MsState* L, struct MsObject* object) {
  if (L == NULL || object == NULL || msObjectTag(object) != MS_TYPE_INSTANCE) {
    return NULL;
  }
  struct MsInstance* instance = (struct MsInstance*)object;
  if (!msExceptionIsExceptionClass(L, instance->klass)) {
    return NULL;
  }
  return (struct MsException*)object;
}

struct MsObject* msExceptionNew(MsState* L, struct MsClass* klass, struct MsObject* message) {
  if (L == NULL || !msExceptionIsExceptionClass(L, klass)
      || !msExceptionMessageValid(L, klass, message)) {
    if (L != NULL && msStateErrorResult(L) == MS_OK) {
      msExceptionTypeError(L, "invalid exception type or message");
    }
    return NULL;
  }
  struct MsException* exception = (struct MsException*)msObjectAlloc(&L->heap, MS_TYPE_INSTANCE,
      sizeof(*exception));
  if (exception == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  exception->instance.klass = klass;
  msNameTableInit(&exception->instance.attrs);
  exception->message = message == NULL ? msHeapNil(&L->heap) : message;
  exception->cause = msHeapNil(&L->heap);
  exception->context = msHeapNil(&L->heap);
  exception->traceback = msHeapNil(&L->heap);
  exception->stringCache = msHeapNil(&L->heap);
  exception->legacyMessage = msHeapNil(&L->heap);
  return (struct MsObject*)exception;
}

bool msExceptionIsA(MsState* L, struct MsObject* object, struct MsClass* klass) {
  struct MsException* exception = msExceptionFromObject(L, object);
  return exception != NULL && msExceptionClassIsA(exception->instance.klass, klass);
}

MsResult msExceptionInstantiate(MsState* L, struct MsClass* klass,
    const struct MsCallArgs* args, struct MsObject** out) {
  if (out == NULL) {
    msExceptionTypeError(L, "exception constructor requires a return slot");
    return msStateErrorResult(L);
  }
  *out = NULL;
  if (args == NULL || args->posLen < 0 || args->kwLen != 0 || args->posLen > 1
      || (args->posLen > 0 && args->pos == NULL)) {
    msExceptionTypeError(L, "%s() takes at most one positional argument",
        msStringData(klass->type.name));
    return msStateErrorResult(L);
  }
  struct MsObject* message = args->posLen == 0 ? msHeapNil(&L->heap) : args->pos[0];
  if (!msExceptionMessageValid(L, klass, message)) {
    msExceptionTypeError(L, "%s() message must be str or nil", msStringData(klass->type.name));
    return msStateErrorResult(L);
  }
  *out = msExceptionNew(L, klass, message);
  return *out == NULL ? msStateErrorResult(L) : MS_OK;
}

struct MsObject* msExceptionStr(MsState* L, struct MsException* exception) {
  MS_ASSERT(L != NULL && exception != NULL);
  if (msObjectTag(exception->stringCache) == MS_TYPE_STRING) {
    return exception->stringCache;
  }
  const struct MsString* typeName = exception->instance.klass->type.name;
  size_t typeLen = msStringByteLen(typeName);
  size_t messageLen = 0;
  const char* messageData = NULL;
  struct MsStrBuf intText;
  msStrBufInit(&intText);
  if (msObjectTag(exception->message) == MS_TYPE_STRING) {
    messageData = msStringData((const struct MsString*)exception->message);
    messageLen = msStringByteLen((const struct MsString*)exception->message);
  } else if (msObjectTag(exception->message) == MS_TYPE_INT) {
    MsResult formatResult = msBigintFormat(exception->message, 10, &intText);
    if (formatResult != MS_OK) {
      msStrBufFree(&intText);
      msStateSetOom(L);
      return NULL;
    }
    messageData = intText.data;
    messageLen = intText.len;
  }
  struct MsStrBuf text;
  msStrBufInit(&text);
  MsResult result = msStrBufPut(&text, msStringData(typeName), typeLen);
  if (result == MS_OK && messageLen != 0) {
    result = msStrBufPut(&text, ": ", 2);
  }
  if (result == MS_OK) {
    result = msStrBufPut(&text, messageData, messageLen);
  }
  msStrBufFree(&intText);
  if (result != MS_OK) {
    msStrBufFree(&text);
    msStateSetOom(L);
    return NULL;
  }
  struct MsString* string = msStringNew(&L->heap, text.data, text.len);
  msStrBufFree(&text);
  if (string == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  exception->stringCache = (struct MsObject*)string;
  return exception->stringCache;
}

bool msExceptionGetAttr(struct MsException* exception, const struct MsString* name,
    struct MsObject** out) {
  MS_ASSERT(exception != NULL && name != NULL && out != NULL);
  if (msExceptionNameIs(name, "message")) {
    *out = exception->message;
  } else if (msExceptionNameIs(name, "__cause__")) {
    *out = exception->cause;
  } else if (msExceptionNameIs(name, "__context__")) {
    *out = exception->context;
  } else if (msExceptionNameIs(name, "traceback")) {
    *out = exception->traceback;
  } else {
    return false;
  }
  return true;
}

bool msExceptionSetAttr(MsState* L, struct MsException* exception, const struct MsString* name,
    struct MsObject* value, MsResult* result) {
  MS_ASSERT(L != NULL && exception != NULL && name != NULL && value != NULL && result != NULL);
  *result = MS_OK;
  if (msExceptionNameIs(name, "message")) {
    if (!msExceptionMessageValid(L, exception->instance.klass, value)) {
      msExceptionTypeError(L, "exception message must be str or nil");
      *result = msStateErrorResult(L);
      return true;
    }
    exception->message = value;
    exception->stringCache = msHeapNil(&L->heap);
    return true;
  }
  if (msExceptionNameIs(name, "__cause__") || msExceptionNameIs(name, "__context__")) {
    if (msObjectTag(value) != MS_TYPE_NIL && msExceptionFromObject(L, value) == NULL) {
      msExceptionTypeError(L, "exception chain must be BaseException or nil");
      *result = msStateErrorResult(L);
      return true;
    }
    if (msExceptionNameIs(name, "__cause__")) {
      exception->cause = value;
    } else {
      exception->context = value;
    }
    return true;
  }
  if (msExceptionNameIs(name, "traceback")) {
    exception->traceback = value;
    return true;
  }
  return false;
}

bool msExceptionDelAttr(MsState* L, struct MsException* exception, const struct MsString* name) {
  MS_ASSERT(L != NULL && exception != NULL && name != NULL);
  struct MsObject* value = NULL;
  if (!msExceptionGetAttr(exception, name, &value)) {
    return false;
  }
  struct MsObject* nil = msHeapNil(&L->heap);
  if (msExceptionNameIs(name, "message")) {
    exception->message = nil;
    exception->stringCache = nil;
  } else if (msExceptionNameIs(name, "__cause__")) {
    exception->cause = nil;
  } else if (msExceptionNameIs(name, "__context__")) {
    exception->context = nil;
  } else {
    exception->traceback = nil;
  }
  return true;
}

static void msExceptionRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
}

static MsResult msExceptionDictPut(MsState* L, struct MsDict* dict, const char* keyText,
    struct MsObject* value) {
  size_t rootDepth = L->gc.rootCount;
  if (value == NULL || msGcRootPush(L, value) != MS_OK) {
    return MS_ERROR_OOM;
  }
  struct MsString* key = msStringFromCStr(&L->heap, keyText);
  MsResult result = key == NULL ? MS_ERROR_OOM : msGcRootPush(L, (struct MsObject*)key);
  if (result == MS_OK) {
    result = msDictSetValue(L, dict, (struct MsObject*)key, value);
  }
  msExceptionRestoreRoots(L, rootDepth);
  return result;
}

MsResult msExceptionCaptureTraceback(MsState* L, struct MsCoroutine* co,
    struct MsException* exception) {
  MS_ASSERT(L != NULL && co != NULL && exception != NULL);
  if (msObjectTag(exception->traceback) != MS_TYPE_NIL) {
    return MS_OK;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* listObject = msNewList(L, co->frameCount);
  if (listObject == NULL || msGcRootPush(L, listObject) != MS_OK) {
    msExceptionRestoreRoots(L, rootDepth);
    return MS_ERROR_OOM;
  }
  MsResult result = MS_OK;
  for (int i = co->frameCount - 1; i >= 0 && result == MS_OK; --i) {
    struct MsCallFrame* frame = &co->frames[i];
    struct MsObject* dictObject = msNewDict(L);
    if (dictObject == NULL || msGcRootPush(L, dictObject) != MS_OK) {
      result = MS_ERROR_OOM;
      break;
    }
    struct MsDict* dict = (struct MsDict*)dictObject;
    struct MsObject* file = frame->proto->sourceFile != NULL
        ? (struct MsObject*)frame->proto->sourceFile
        : (struct MsObject*)msStringFromCStr(&L->heap, "<unknown>");
    result = msExceptionDictPut(L, dict, "file", file);
    struct MsObject* line = (struct MsObject*)msIntNew(&L->heap,
        (int64_t)msProtoLineAt(frame->proto, frame->pc - 1));
    if (result == MS_OK) {
      result = msExceptionDictPut(L, dict, "line", line);
    }
    struct MsObject* function = NULL;
    if (frame->function == NULL || frame->proto->name == NULL) {
      function = (struct MsObject*)msStringFromCStr(&L->heap, "<module>");
    } else {
      function = (struct MsObject*)frame->proto->name;
    }
    if (result == MS_OK) {
      result = msExceptionDictPut(L, dict, "function", function);
    }
    if (result == MS_OK) {
      result = msListAppendValue(L, (struct MsList*)listObject, dictObject);
    }
    msGcRootPop(L);
  }
  if (result == MS_OK) {
    exception->traceback = listObject;
  }
  msExceptionRestoreRoots(L, rootDepth);
  return result;
}

static struct MsObject* msExceptionDictGet(MsState* L, const struct MsDict* dict, const char* keyText) {
  struct MsString* key = msStringFromCStr(&L->heap, keyText);
  if (key == NULL) {
    return NULL;
  }
  return msDictGetValue(L, (struct MsDict*)dict, (struct MsObject*)key);
}

static void msExceptionPrintTraceback(MsState* L, struct MsException* exception, FILE* out) {
  if (msObjectTag(exception->traceback) != MS_TYPE_LIST) {
    return;
  }
  struct MsList* list = (struct MsList*)exception->traceback;
  fputs("Traceback (most recent call last):\n", out);
  for (int64_t i = msListLen(list) - 1; i >= 0; --i) {
    struct MsObject* item = list->items[i];
    if (msObjectTag(item) != MS_TYPE_DICT) {
      continue;
    }
    struct MsDict* dict = (struct MsDict*)item;
    struct MsObject* file = msExceptionDictGet(L, dict, "file");
    struct MsObject* line = msExceptionDictGet(L, dict, "line");
    struct MsObject* function = msExceptionDictGet(L, dict, "function");
    if (file == NULL || line == NULL || function == NULL
        || msObjectTag(file) != MS_TYPE_STRING || msObjectTag(line) != MS_TYPE_INT
        || msObjectTag(function) != MS_TYPE_STRING) {
      continue;
    }
    fprintf(out, "  File \"%s\", line %lld, in %s\n", msStringData((struct MsString*)file),
        (long long)msIntWordValue(line), msStringData((struct MsString*)function));
  }
}

static void msExceptionPrintChain(MsState* L, struct MsException* exception, FILE* out,
    struct MsException** seen, int depth) {
  if (depth >= 64) {
    fputs("exception chain is too deep\n", out);
    return;
  }
  for (int i = 0; i < depth; ++i) {
    if (seen[i] == exception) {
      fputs("exception chain contains a cycle\n", out);
      return;
    }
  }
  seen[depth] = exception;
  bool hasCause = msObjectTag(exception->cause) != MS_TYPE_NIL;
  struct MsObject* linked = hasCause ? exception->cause : exception->context;
  struct MsException* parent = msExceptionFromObject(L, linked);
  if (parent != NULL) {
    msExceptionPrintChain(L, parent, out, seen, depth + 1);
    fputs(hasCause
        ? "\nThe above exception was the direct cause of the following exception:\n\n"
        : "\nDuring handling of the above exception, another exception occurred:\n\n", out);
  }
  msExceptionPrintTraceback(L, exception, out);
  struct MsObject* text = msExceptionStr(L, exception);
  if (text != NULL) {
    fprintf(out, "%s\n", msStringData((struct MsString*)text));
  }
}

void msExceptionPrintUncaught(MsState* L, struct MsObject* object, FILE* out) {
  if (L == NULL || object == NULL || out == NULL) {
    return;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msGcRootPush(L, object) != MS_OK) {
    return;
  }
  struct MsException* exception = msExceptionFromObject(L, object);
  if (exception != NULL) {
    struct MsException* seen[64];
    msExceptionPrintChain(L, exception, out, seen, 0);
  } else {
    const char* message = msStateErrorMessage(L);
    fputs(message == NULL ? "mslang: evaluation failed\n" : message, out);
  }
  msExceptionRestoreRoots(L, rootDepth);
}

bool msExceptionSystemExitCode(MsState* L, struct MsObject* object, FILE* out, int* exitCode) {
  if (L == NULL || object == NULL || exitCode == NULL
      || !msExceptionIsA(L, object, msExceptionTypeOf(L, MS_EXC_SYSTEM_EXIT))) {
    return false;
  }
  struct MsException* exception = msExceptionFromObject(L, object);
  if (msObjectTag(exception->message) == MS_TYPE_INT) {
    int64_t value = 0;
    if (msIntToInt64Checked(exception->message, &value)) {
      *exitCode = (int)value;
    } else {
      *exitCode = 1;
    }
  } else if (msObjectTag(exception->message) == MS_TYPE_STRING) {
    struct MsString* message = (struct MsString*)exception->message;
    if (out != NULL) {
      fwrite(msStringData(message), 1, msStringByteLen(message), out);
      fputc('\n', out);
    }
    *exitCode = 1;
  } else {
    *exitCode = 0;
  }
  return true;
}
