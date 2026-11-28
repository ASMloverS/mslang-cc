#include "object/ms_exception.h"

#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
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
      && klass == msExceptionTypeOf(L, MS_EXC_SYSTEM_EXIT);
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
    klass->base = def->parent < 0 ? NULL : L->exceptionTypes[def->parent];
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
  for (const struct MsClass* current = klass; current != NULL; current = current->base) {
    if (current == parent) {
      return true;
    }
  }
  return false;
}

bool msExceptionIsExceptionClass(MsState* L, const struct MsClass* klass) {
  return L != NULL && msExceptionClassIsA(klass, msExceptionTypeOf(L, MS_EXC_BASE_EXCEPTION));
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
        msStringData(klass->name));
    return msStateErrorResult(L);
  }
  struct MsObject* message = args->posLen == 0 ? msHeapNil(&L->heap) : args->pos[0];
  if (!msExceptionMessageValid(L, klass, message)) {
    msExceptionTypeError(L, "%s() message must be str or nil", msStringData(klass->name));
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
  const struct MsString* typeName = exception->instance.klass->name;
  size_t typeLen = msStringByteLen(typeName);
  size_t messageLen = 0;
  const char* messageData = NULL;
  char intBuffer[32];
  if (msObjectTag(exception->message) == MS_TYPE_STRING) {
    messageData = msStringData((const struct MsString*)exception->message);
    messageLen = msStringByteLen((const struct MsString*)exception->message);
  } else if (msObjectTag(exception->message) == MS_TYPE_INT) {
    int written = snprintf(intBuffer, sizeof(intBuffer), "%lld",
        (long long)msIntWordValue(exception->message));
    if (written < 0) {
      msStateSetOom(L);
      return NULL;
    }
    messageData = intBuffer;
    messageLen = (size_t)written;
  }
  size_t separatorLen = messageLen == 0 ? 0 : 2;
  if (typeLen > SIZE_MAX - separatorLen || typeLen + separatorLen > SIZE_MAX - messageLen) {
    msStateSetOom(L);
    return NULL;
  }
  size_t len = typeLen + separatorLen + messageLen;
  char* text = msAlloc(len + 1);
  if (text == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  memcpy(text, msStringData(typeName), typeLen);
  if (separatorLen != 0) {
    memcpy(text + typeLen, ": ", 2);
    memcpy(text + typeLen + 2, messageData, messageLen);
  }
  struct MsString* string = msStringNew(&L->heap, text, len);
  msFree(text);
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

bool msExceptionHasAttr(const struct MsException* exception, const struct MsString* name) {
  struct MsObject* ignored = NULL;
  return msExceptionGetAttr((struct MsException*)exception, name, &ignored);
}
