#ifndef MSLANG_SRC_OBJECT_MS_EXCEPTION_H_
#define MSLANG_SRC_OBJECT_MS_EXCEPTION_H_

#include <stdbool.h>
#include <stdio.h>

#include <mslang/error.h>
#include <mslang/state.h>

#include "object/ms_class.h"
#include "vm/ms_function.h"

struct MsCoroutine;

typedef enum {
  MS_EXC_BASE_EXCEPTION,
  MS_EXC_SYSTEM_EXIT,
  MS_EXC_KEYBOARD_INTERRUPT,
  MS_EXC_EXCEPTION,
  MS_EXC_ARITHMETIC_ERROR,
  MS_EXC_ZERO_DIVISION_ERROR,
  MS_EXC_OVERFLOW_ERROR,
  MS_EXC_ASSERTION_ERROR,
  MS_EXC_ATTRIBUTE_ERROR,
  MS_EXC_CHANNEL_CLOSED_ERROR,
  MS_EXC_EOF_ERROR,
  MS_EXC_IMPORT_ERROR,
  MS_EXC_LOOKUP_ERROR,
  MS_EXC_INDEX_ERROR,
  MS_EXC_KEY_ERROR,
  MS_EXC_NAME_ERROR,
  MS_EXC_OS_ERROR,
  MS_EXC_FILE_NOT_FOUND_ERROR,
  MS_EXC_PERMISSION_ERROR,
  MS_EXC_TIMEOUT_ERROR,
  MS_EXC_RUNTIME_ERROR,
  MS_EXC_RECURSION_ERROR,
  MS_EXC_NOT_IMPLEMENTED_ERROR,
  MS_EXC_CANCELLED_ERROR,
  MS_EXC_STOP_ITERATION,
  MS_EXC_TYPE_ERROR,
  MS_EXC_VALUE_ERROR,
  MS_EXC_UNICODE_ERROR,
  MS_EXC_COUNT
} MsExceptionId;

struct MsException {
  struct MsInstance instance;
  struct MsObject* message;
  struct MsObject* cause;
  struct MsObject* context;
  struct MsObject* traceback;
  struct MsObject* stringCache;
  struct MsObject* legacyMessage;
};

MsResult msExceptionInitTypes(MsState* L);
struct MsClass* msExceptionTypeOf(MsState* L, MsExceptionId id);
bool msExceptionIsExceptionClass(MsState* L, const struct MsClass* klass);
struct MsException* msExceptionFromObject(MsState* L, struct MsObject* object);
struct MsObject* msExceptionNew(MsState* L, struct MsClass* klass, struct MsObject* message);
bool msExceptionClassIsA(const struct MsClass* klass, const struct MsClass* parent);
bool msExceptionIsA(MsState* L, struct MsObject* object, struct MsClass* klass);
MsResult msExceptionInstantiate(MsState* L, struct MsClass* klass,
    const struct MsCallArgs* args, struct MsObject** out);
struct MsObject* msExceptionStr(MsState* L, struct MsException* exception);
bool msExceptionGetAttr(struct MsException* exception, const struct MsString* name,
    struct MsObject** out);
bool msExceptionSetAttr(MsState* L, struct MsException* exception, const struct MsString* name,
    struct MsObject* value, MsResult* result);
bool msExceptionDelAttr(MsState* L, struct MsException* exception, const struct MsString* name);
bool msExceptionHasAttr(const struct MsException* exception, const struct MsString* name);
MsResult msExceptionCaptureTraceback(MsState* L, struct MsCoroutine* co,
    struct MsException* exception);
void msExceptionPrintUncaught(MsState* L, struct MsObject* object, FILE* out);
bool msExceptionSystemExitCode(MsState* L, struct MsObject* object, FILE* out, int* exitCode);

#endif  // MSLANG_SRC_OBJECT_MS_EXCEPTION_H_
