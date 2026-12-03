#include "vm/ms_vm.h"

#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_bigint.h"
#include "object/ms_class.h"
#include "object/ms_ctype.h"
#include "object/ms_dict.h"
#include "object/ms_format.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_module.h"
#include "object/ms_operator.h"
#include "object/ms_slice.h"
#include "object/ms_str_op.h"
#include "object/ms_string.h"
#include "module/ms_module.h"
#include "platform/ms_path.h"
#include "vm/ms_builtin.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static MsResult msVmRuntimeError(MsState* L, const char* message) {
  msRaiseRuntimeError(L, "%s", message);
  return msStateErrorResult(L) == MS_ERROR_OOM ? MS_ERROR_OOM : MS_ERROR_RUNTIME;
}

static MsResult msVmOom(MsState* L) {
  msRaiseRuntimeError(L, "out of memory");
  L->errorResult = MS_ERROR_OOM;
  return MS_ERROR_OOM;
}

static MsResult msVmErrorAt(MsState* L, const struct MsCallFrame* frame, const char* message) {
  const char* sourceFile = "<unknown>";
  if (frame->proto != NULL && frame->proto->sourceFile != NULL) {
    sourceFile = msStringData(frame->proto->sourceFile);
  }
  uint32_t line = 0;
  if (frame->proto != NULL) {
    line = msProtoLineAt(frame->proto, frame->pc - 1);
  }
  msRaiseRuntimeError(L, "%s:%u: %s", sourceFile, (unsigned)line, message);
  return msStateErrorResult(L) == MS_ERROR_OOM ? MS_ERROR_OOM : MS_ERROR_RUNTIME;
}

static bool msVmMessageHasLocation(const char* message) {
  const char* locationEnd = strstr(message, ": ");
  if (locationEnd == NULL) {
    return false;
  }
  const char* lineStart = locationEnd;
  while (lineStart > message && lineStart[-1] >= '0' && lineStart[-1] <= '9') {
    --lineStart;
  }
  return lineStart < locationEnd && lineStart > message + 1 && lineStart[-1] == ':';
}

static MsResult msVmWrapErrorAt(MsState* L, const struct MsCallFrame* frame) {
  if (msStateErrorResult(L) == MS_ERROR_OOM) {
    return MS_ERROR_OOM;
  }
  const char* message = msStateErrorMessage(L);
  if (message == NULL) {
    message = "operation failed";
  }
  if (msVmMessageHasLocation(message)) {
    return MS_ERROR_RUNTIME;
  }
  return msVmErrorAt(L, frame, message);
}

static MsResult msVmPropagatedErrorAt(MsState* L, const struct MsCallFrame* frame) {
  if (L->error != NULL && msObjectTag(L->error) != MS_TYPE_STRING) {
    return MS_ERROR_RUNTIME;
  }
  return msVmWrapErrorAt(L, frame);
}

static struct MsObject* msVmConstAt(MsState* L, const struct MsCallFrame* frame,
    int index, MsResult* result) {
  if (index < 0 || index >= frame->proto->constsLen || frame->proto->consts == NULL
      || frame->proto->consts[index] == NULL) {
    *result = msVmErrorAt(L, frame, "constant index out of bounds");
    return NULL;
  }
  return frame->proto->consts[index];
}

static MsResult msVmUndefinedGlobalAt(MsState* L, const struct MsCallFrame* frame,
    const struct MsString* name) {
  const char* sourceFile = "<unknown>";
  if (frame->proto != NULL && frame->proto->sourceFile != NULL) {
    sourceFile = msStringData(frame->proto->sourceFile);
  }
  uint32_t line = 0;
  if (frame->proto != NULL) {
    line = msProtoLineAt(frame->proto, frame->pc - 1);
  }
  msRaiseRuntimeError(L, "%s:%u: undefined name '%s'", sourceFile, (unsigned)line, msStringData(name));
  return msStateErrorResult(L) == MS_ERROR_OOM ? MS_ERROR_OOM : MS_ERROR_RUNTIME;
}

static void msVmJumpBy(struct MsCallFrame* frame, int32_t offset) {
  int64_t target = (int64_t)frame->pc + offset;
  frame->pc = target < 0 ? -1 : target > INT_MAX ? INT_MAX : (int)target;
}

static MsResult msVmEnsureStack(MsState* L, struct MsCoroutine* co, int needed) {
  if (needed < 0 || needed > MS_VM_STACK_MAX_CAP) {
    return msVmRuntimeError(L, "stack overflow");
  }
  if (needed <= co->stackCap) {
    return MS_OK;
  }

  int newCap = co->stackCap == 0 ? MS_VM_STACK_INIT_CAP : co->stackCap;
  while (newCap < needed) {
    if (newCap > MS_VM_STACK_MAX_CAP / 2) {
      newCap = MS_VM_STACK_MAX_CAP;
    } else {
      newCap *= 2;
    }
  }
  if ((size_t)newCap > SIZE_MAX / sizeof(*co->stack)) {
    return msVmOom(L);
  }
  struct MsObject** oldStack = co->stack;
  struct MsObject** stack = msRealloc(oldStack, (size_t)newCap * sizeof(*stack));
  if (stack == NULL) {
    return msVmOom(L);
  }
  co->stack = stack;
  co->stackCap = newCap;
  msUpvalueFixStack(co, oldStack);
  return MS_OK;
}

MsResult msVmRootPush(MsState* L, struct MsObject* value) {
  if (L == NULL) {
    return MS_ERROR_RUNTIME;
  }
  return msGcRootPush(L, value);
}

void msVmRootPop(MsState* L) {
  msGcRootPop(L);
}

static const struct MsTryBlock* msVmFindTryBlock(const struct MsProto* proto, int pc) {
  if (proto == NULL || pc < 0) {
    return NULL;
  }
  const struct MsTryBlock* best = NULL;
  uint32_t bestWidth = UINT32_MAX;
  for (int i = 0; i < proto->tryBlocksLen; ++i) {
    const struct MsTryBlock* entry = &proto->tryBlocks[i];
    if ((uint32_t)pc < entry->pcStart || (uint32_t)pc >= entry->pcEnd
        || (entry->handlerPc == MS_PROTO_PC_NONE && entry->finallyPc == MS_PROTO_PC_NONE)) {
      continue;
    }
    uint32_t width = entry->pcEnd - entry->pcStart;
    if (best == NULL || width < bestWidth) {
      best = entry;
      bestWidth = width;
    }
  }
  return best;
}

static struct MsObject* msVmActiveException(MsState* L, struct MsCoroutine* co) {
  for (int frameIndex = co->frameCount - 1; frameIndex >= 0; --frameIndex) {
    struct MsCallFrame* frame = &co->frames[frameIndex];
    const struct MsTryBlock* best = NULL;
    uint32_t bestWidth = UINT32_MAX;
    int pc = frame->pc - 1;
    for (int i = 0; i < frame->proto->tryBlocksLen; ++i) {
      const struct MsTryBlock* entry = &frame->proto->tryBlocks[i];
      if (entry->handlerPc != MS_PROTO_PC_NONE || entry->excSlot == MS_NO_SLOT
          || pc < 0 || (uint32_t)pc < entry->pcStart || (uint32_t)pc >= entry->pcEnd) {
        continue;
      }
      uint32_t width = entry->pcEnd - entry->pcStart;
      if (best == NULL || width < bestWidth) {
        best = entry;
        bestWidth = width;
      }
    }
    if (best == NULL) {
      continue;
    }
    if (best->excSlot >= frame->proto->localCount) {
      return NULL;
    }
    struct MsObject* active = co->stack[frame->baseIndex + best->excSlot];
    return msExceptionFromObject(L, active) == NULL ? NULL : active;
  }
  return NULL;
}

static void msVmRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static MsResult msVmRaiseAt(MsState* L, struct MsCoroutine* co, int stopAt,
    struct MsObject* value, bool reraise) {
  size_t rootDepth = L->gc.rootCount;
  if (value == NULL || msVmRootPush(L, value) != MS_OK) {
    return MS_ERROR_OOM;
  }
  struct MsObject* exceptionObject = value;
  if (!reraise && msExceptionFromObject(L, value) == NULL) {
    if (msObjectTag(value) == MS_TYPE_CLASS
        && msExceptionIsExceptionClass(L, (const struct MsClass*)value)) {
      struct MsCallArgs args = {0};
      if (msVmCallObject(L, co, value, &args, &exceptionObject) != MS_OK) {
        msVmRestoreRoots(L, rootDepth);
        return msStateErrorResult(L);
      }
    } else {
      struct MsObject* message = (struct MsObject*)msStringFromCStr(&L->heap,
          "raised object must be BaseException or an exception class");
      exceptionObject = msExceptionNew(L, msExceptionTypeOf(L, MS_EXC_TYPE_ERROR), message);
      if (exceptionObject == NULL) {
        msVmRestoreRoots(L, rootDepth);
        return msStateErrorResult(L);
      }
    }
  }
  if (msExceptionFromObject(L, exceptionObject) == NULL) {
    msVmRestoreRoots(L, rootDepth);
    return msVmRuntimeError(L, "invalid pending exception");
  }
  if (exceptionObject != value && msVmRootPush(L, exceptionObject) != MS_OK) {
    msVmRestoreRoots(L, rootDepth);
    return MS_ERROR_OOM;
  }
  struct MsException* exception = msExceptionFromObject(L, exceptionObject);
  if (!reraise && msObjectTag(exception->traceback) == MS_TYPE_NIL) {
    if (msObjectTag(exception->cause) == MS_TYPE_NIL) {
      struct MsObject* active = msVmActiveException(L, co);
      if (active != NULL && active != exceptionObject) {
        exception->context = active;
      }
    }
    msStateClearError(L);
    MsResult captureResult = msExceptionCaptureTraceback(L, co, exception);
    if (captureResult != MS_OK) {
      msStateSetOom(L);
      msVmRestoreRoots(L, rootDepth);
      return captureResult;
    }
  }

  while (co->frameCount > stopAt) {
    struct MsCallFrame* frame = &co->frames[co->frameCount - 1];
    co->stackTop = frame->baseIndex + frame->proto->localCount;
    const struct MsTryBlock* entry = msVmFindTryBlock(frame->proto, frame->pc - 1);
    if (entry != NULL) {
      uint16_t slot = MS_NO_SLOT;
      int target = -1;
      if (entry->handlerPc != MS_PROTO_PC_NONE) {
        slot = entry->excSlot;
        target = (int)entry->handlerPc;
      } else if (entry->finallyPc != MS_PROTO_PC_NONE) {
        slot = entry->pendingSlot;
        target = (int)entry->finallyPc;
      }
      if (slot != MS_NO_SLOT && slot < frame->proto->localCount && target >= 0
          && target < frame->proto->codeLen) {
        msUpvalueClose(co, co->stack + frame->baseIndex + slot);
        co->stack[frame->baseIndex + slot] = exceptionObject;
        frame->pc = target;
        msStateClearError(L);
        msVmRestoreRoots(L, rootDepth);
        return MS_OK;
      }
    }
    msUpvalueClose(co, co->stack + frame->baseIndex);
    co->stackTop = frame->baseIndex - 1;
    --co->frameCount;
  }
  L->error = exceptionObject;
  L->errorResult = MS_ERROR_RUNTIME;
  msVmRestoreRoots(L, rootDepth);
  return MS_ERROR_RUNTIME;
}

static MsResult msVmRaiseLegacyAt(MsState* L, struct MsCoroutine* co, int stopAt) {
  struct MsLegacyException {
    const char* prefix;
    MsExceptionId id;
  };
  static const struct MsLegacyException mappings[] = {
    {"AssertionError", MS_EXC_ASSERTION_ERROR},
    {"ZeroDivisionError", MS_EXC_ZERO_DIVISION_ERROR},
    {"NotImplementedError", MS_EXC_NOT_IMPLEMENTED_ERROR},
    {"RecursionError", MS_EXC_RECURSION_ERROR},
    {"AttributeError", MS_EXC_ATTRIBUTE_ERROR},
    {"OverflowError", MS_EXC_OVERFLOW_ERROR},
    {"IndexError", MS_EXC_INDEX_ERROR},
    {"KeyError", MS_EXC_KEY_ERROR},
    {"NameError", MS_EXC_NAME_ERROR},
    {"TypeError", MS_EXC_TYPE_ERROR},
    {"ValueError", MS_EXC_VALUE_ERROR},
    {"OSError", MS_EXC_OS_ERROR},
    {"RuntimeError", MS_EXC_RUNTIME_ERROR},
    {"ImportError", MS_EXC_IMPORT_ERROR},
    {"StopIteration", MS_EXC_STOP_ITERATION},
  };
  const char* message = msStateErrorMessage(L);
  if (message == NULL) {
    message = "operation failed";
  }
  const char* body = message;
  if (msVmMessageHasLocation(message)) {
    body = strstr(message, ": ") + 2;
  }
  MsExceptionId id = MS_EXC_RUNTIME_ERROR;
  for (size_t i = 0; i < MS_ARRAY_LEN(mappings); ++i) {
    size_t len = strlen(mappings[i].prefix);
    if (strncmp(body, mappings[i].prefix, len) == 0 && body[len] == ':') {
      id = mappings[i].id;
      body += len + 1;
      if (body[0] == ' ') {
        ++body;
      }
      break;
    }
  }
  if (id == MS_EXC_RUNTIME_ERROR) {
    if (strcmp(body, "division by zero") == 0 || strcmp(body, "modulo by zero") == 0) {
      id = MS_EXC_ZERO_DIVISION_ERROR;
    } else if (strncmp(body, "undefined name '", 16) == 0) {
      id = MS_EXC_NAME_ERROR;
    }
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* text = (struct MsObject*)msStringFromCStr(&L->heap, body);
  if (text == NULL || msVmRootPush(L, text) != MS_OK) {
    msStateSetOom(L);
    msVmRestoreRoots(L, rootDepth);
    return MS_ERROR_OOM;
  }
  struct MsObject* exception = msExceptionNew(L, msExceptionTypeOf(L, id), text);
  if (exception == NULL) {
    msVmRestoreRoots(L, rootDepth);
    return msStateErrorResult(L);
  }
  ((struct MsException*)exception)->legacyMessage = L->error;
  L->error = exception;
  L->errorResult = MS_ERROR_RUNTIME;
  msVmRestoreRoots(L, rootDepth);
  return msVmRaiseAt(L, co, stopAt, exception, false);
}

static MsResult msVmRaiseFromAt(MsState* L, struct MsCoroutine* co, int stopAt,
    struct MsObject* value, struct MsObject* cause) {
  size_t rootDepth = L->gc.rootCount;
  if (value == NULL || cause == NULL || msVmRootPush(L, value) != MS_OK
      || msVmRootPush(L, cause) != MS_OK) {
    msVmRestoreRoots(L, rootDepth);
    return MS_ERROR_OOM;
  }
  MsResult result = MS_OK;
  if (msExceptionFromObject(L, cause) == NULL) {
    struct MsObject* text = (struct MsObject*)msStringFromCStr(&L->heap,
        "exception cause must be a BaseException instance");
    if (text == NULL || msVmRootPush(L, text) != MS_OK) {
      result = MS_ERROR_OOM;
    } else {
      struct MsObject* typeError = msExceptionNew(L, msExceptionTypeOf(L, MS_EXC_TYPE_ERROR), text);
      result = typeError == NULL ? msStateErrorResult(L)
          : msVmRaiseAt(L, co, stopAt, typeError, false);
    }
  } else if (msObjectTag(value) == MS_TYPE_CLASS
      && msExceptionIsExceptionClass(L, (const struct MsClass*)value)) {
    struct MsCallArgs args = {0};
    struct MsObject* exception = NULL;
    result = msVmCallObject(L, co, value, &args, &exception);
    if (result == MS_OK) {
      ((struct MsException*)exception)->cause = cause;
      result = msVmRaiseAt(L, co, stopAt, exception, false);
    }
  } else if (msExceptionFromObject(L, value) != NULL) {
    ((struct MsException*)value)->cause = cause;
    result = msVmRaiseAt(L, co, stopAt, value, false);
  } else {
    result = msVmRaiseAt(L, co, stopAt, value, false);
  }
  msVmRestoreRoots(L, rootDepth);
  return result;
}

MsResult msVmRaise(MsState* L, struct MsCoroutine* co, struct MsObject* value) {
  if (L == NULL || co == NULL) {
    return MS_ERROR_RUNTIME;
  }
  return msVmRaiseAt(L, co, 0, value, false);
}

MsResult msVmRaiseFmt(MsState* L, struct MsCoroutine* co, MsExceptionId id, const char* fmt, ...) {
  if (L == NULL || co == NULL || fmt == NULL) {
    return MS_ERROR_RUNTIME;
  }
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "", NULL, fmt, args);
  va_end(args);
  if (msStateErrorResult(L) == MS_ERROR_OOM) {
    return MS_ERROR_OOM;
  }
  struct MsObject* message = L->error;
  struct MsObject* exception = msExceptionNew(L, msExceptionTypeOf(L, id), message);
  if (exception == NULL) {
    return msStateErrorResult(L);
  }
  msStateClearError(L);
  return msVmRaise(L, co, exception);
}

static void msVmRootRestore(MsState* L, size_t rootCount) {
  while (L->gc.rootCount > rootCount) {
    msGcRootPop(L);
  }
}

static MsResult msVmRootCallArgs(MsState* L, const struct MsCallArgs* args) {
  size_t rootCount = L->gc.rootCount;
  for (int i = 0; i < args->posLen; ++i) {
    if (msGcRootPush(L, args->pos[i]) != MS_OK) {
      msVmRootRestore(L, rootCount);
      return MS_ERROR_OOM;
    }
  }
  for (int i = 0; i < args->kwLen; ++i) {
    if (msGcRootPush(L, (struct MsObject*)args->kwNames[i]) != MS_OK
        || msGcRootPush(L, args->kwValues[i]) != MS_OK) {
      msVmRootRestore(L, rootCount);
      return MS_ERROR_OOM;
    }
  }
  return MS_OK;
}

static MsResult msVmEnsureFrames(MsState* L, struct MsCoroutine* co, int needed) {
  if (needed < 0 || needed > MS_VM_FRAMES_MAX) {
    return msVmRuntimeError(L, "call stack overflow");
  }
  if (needed <= co->framesCap) {
    return MS_OK;
  }

  int newCap = co->framesCap == 0 ? MS_VM_FRAMES_INIT_CAP : co->framesCap;
  while (newCap < needed) {
    if (newCap > MS_VM_FRAMES_MAX / 2) {
      newCap = MS_VM_FRAMES_MAX;
    } else {
      newCap *= 2;
    }
  }
  if ((size_t)newCap > SIZE_MAX / sizeof(*co->frames)) {
    return msVmOom(L);
  }
  struct MsCallFrame* frames = msRealloc(co->frames, (size_t)newCap * sizeof(*frames));
  if (frames == NULL) {
    return msVmOom(L);
  }
  co->frames = frames;
  co->framesCap = newCap;
  return MS_OK;
}

static MsResult msVmEnsureScratch(MsState* L, struct MsCoroutine* co, int needed) {
  if (needed < 0) {
    return msVmRuntimeError(L, "invalid scratch size");
  }
  if (needed <= co->scratchCap) {
    return MS_OK;
  }
  int newCap = co->scratchCap == 0 ? 8 : co->scratchCap;
  while (newCap < needed) {
    if (newCap > INT_MAX / 2) {
      newCap = needed;
      break;
    }
    newCap *= 2;
  }
  if ((size_t)newCap > SIZE_MAX / sizeof(*co->scratch)) {
    return msVmOom(L);
  }
  struct MsObject** scratch = msRealloc(co->scratch, (size_t)newCap * sizeof(*scratch));
  if (scratch == NULL) {
    return msVmOom(L);
  }
  memset(scratch + co->scratchCap, 0, (size_t)(newCap - co->scratchCap) * sizeof(*scratch));
  co->scratch = scratch;
  co->scratchCap = newCap;
  return MS_OK;
}

static MsResult msVmInvokeCFunction(MsState* L, MsCFunction function,
    const struct MsCallArgs* args, struct MsObject** out) {
  if (out == NULL) {
    return msVmRuntimeError(L, "null C return slot");
  }
  *out = NULL;
  if (function == NULL || args == NULL || args->posLen < 0 || args->kwLen < 0
      || (args->posLen > 0 && args->pos == NULL)
      || (args->kwLen > 0 && (args->kwNames == NULL || args->kwValues == NULL))
      || args->kwLen > (INT_MAX - args->posLen) / 2) {
    return msVmRuntimeError(L, "invalid C call arguments");
  }
  int callbackArgc = args->posLen + 2 * args->kwLen;
  if ((size_t)callbackArgc > SIZE_MAX / sizeof(struct MsObject*)) {
    return msVmOom(L);
  }
  struct MsObject** argv = NULL;
  if (callbackArgc > 0) {
    argv = msAlloc((size_t)callbackArgc * sizeof(*argv));
    if (argv == NULL) {
      return msVmOom(L);
    }
  }
  if (args->posLen > 0) {
    memcpy(argv, args->pos, (size_t)args->posLen * sizeof(*argv));
  }
  for (int i = 0; i < args->kwLen; ++i) {
    argv[args->posLen + 2 * i] = (struct MsObject*)args->kwNames[i];
    argv[args->posLen + 2 * i + 1] = args->kwValues[i];
  }
  size_t rootCount = L->gc.rootCount;
  MsResult rootResult = msVmRootCallArgs(L, args);
  if (rootResult != MS_OK) {
    msFree(argv);
    return rootResult;
  }
  int64_t oldKeywordCount = L->cKeywordCount;
  L->cKeywordCount = args->kwLen;
  *out = function(L, callbackArgc, argv);
  L->cKeywordCount = oldKeywordCount;
  msVmRootRestore(L, rootCount);
  msFree(argv);
  return MS_OK;
}

static MsResult msVmDecodeCallArgs(MsState* L, struct MsCoroutine* co, const struct MsCallFrame* frame,
    uint32_t instr, struct MsCallArgs* args, int* outBase) {
  MsOpCode op = msOpDecodeOp(instr);
  int positionalCount = msOpDecodeA(instr);
  int keywordCount = 0;
  struct MsString** keywordNames = NULL;
  // TAIL_CALL uses Bx == 0 for positional calls and keyword table index + 1 otherwise.
  bool hasKeywords = op == MS_OP_CALL_KW || (op == MS_OP_TAIL_CALL && msOpDecodeBx(instr) != 0);
  MsResult result = MS_OK;
  if (hasKeywords) {
    int namesIndex = op == MS_OP_TAIL_CALL ? msOpDecodeBx(instr) - 1 : msOpDecodeBx(instr);
    struct MsObject* namesObject = msVmConstAt(L, frame, namesIndex, &result);
    if (namesObject == NULL) {
      return result;
    }
    if (msObjectTag(namesObject) != MS_TYPE_LIST) {
      return msVmErrorAt(L, frame, "invalid keyword name table");
    }
    struct MsList* names = (struct MsList*)namesObject;
    if (names->len < 0 || names->len > INT_MAX || (names->len > 0 && names->items == NULL)) {
      return msVmErrorAt(L, frame, "invalid keyword name table");
    }
    keywordCount = (int)names->len;
    if (keywordCount > (INT_MAX - positionalCount) / 2) {
      return msVmErrorAt(L, frame, "invalid call stack");
    }
    for (int i = 0; i < keywordCount; ++i) {
      if (names->items[i] == NULL || msObjectTag(names->items[i]) != MS_TYPE_STRING) {
        return msVmErrorAt(L, frame, "invalid keyword argument name");
      }
    }
    keywordNames = (struct MsString**)names->items;
  }
  int base = co->stackTop - positionalCount - keywordCount;
  int evaluationBase = frame->baseIndex + frame->proto->localCount;
  if (base < 1 || base <= evaluationBase) {
    return msVmErrorAt(L, frame, "invalid call stack");
  }
  args->pos = co->stack + base;
  args->posLen = positionalCount;
  args->kwNames = keywordNames;
  args->kwValues = co->stack + base + positionalCount;
  args->kwLen = keywordCount;
  *outBase = base;
  return MS_OK;
}

static MsResult msVmTailCallFunctionAt(MsState* L, struct MsCoroutine* co,
    struct MsFunction* function, const struct MsCallArgs* args) {
  struct MsProto* proto = function != NULL ? function->proto : NULL;
  if (proto == NULL || args == NULL || args->posLen < 0 || args->kwLen < 0 || co->frameCount <= 0) {
    return msVmRuntimeError(L, "invalid frame arguments");
  }
  if (proto->paramCount < 0 || proto->paramCount > 256 || proto->stackSize < 0) {
    return msVmRuntimeError(L, "invalid frame layout");
  }
  int boundCount = proto->paramCount + (proto->hasVarArgs ? 1 : 0) + (proto->hasKwArgs ? 1 : 0);
  if (proto->localCount < boundCount) {
    return msVmRuntimeError(L, "invalid frame layout");
  }
  struct MsCallFrame* frame = &co->frames[co->frameCount - 1];
  int base = frame->baseIndex;
  int64_t windowEnd = (int64_t)base + proto->localCount + proto->stackSize;
  if (base < 1 || windowEnd > MS_VM_STACK_MAX_CAP || windowEnd > INT_MAX) {
    return msVmRuntimeError(L, "stack overflow");
  }

  MsResult result = msVmEnsureScratch(L, co, boundCount);
  if (result != MS_OK) {
    return result;
  }
  size_t rootCount = L->gc.rootCount;
  result = msVmRootCallArgs(L, args);
  if (result == MS_OK) {
    co->scratchLen = boundCount;
    result = msFunctionBindArgs(L, function, args, co->scratch);
    co->scratchLen = 0;
  }
  msVmRootRestore(L, rootCount);
  if (result != MS_OK) {
    return result;
  }
  result = msVmEnsureStack(L, co, (int)windowEnd);
  if (result != MS_OK) {
    return result;
  }

  msUpvalueClose(co, co->stack + base);
  if (boundCount > 0) {
    memcpy(co->stack + base, co->scratch, (size_t)boundCount * sizeof(*co->scratch));
  }
  for (int i = boundCount; i < proto->localCount; ++i) {
    co->stack[base + i] = msNewNil(L);
  }
  co->stackTop = base + proto->localCount;
  frame->function = function;
  frame->proto = proto;
  if (function->module != NULL) {
    frame->module = function->module;
  }
  frame->pc = 0;
  frame->upvalues = function->upvalues;
  frame->upvalueCount = function->upvalueCount;
  return MS_OK;
}

static bool msVmReturnValue(struct MsCoroutine* co, const struct MsCallFrame* frame,
    struct MsObject* value, int stopAt) {
  msUpvalueClose(co, co->stack + frame->baseIndex);
  int returnSlot = frame->baseIndex - 1;
  co->stackTop = returnSlot;
  --co->frameCount;
  co->stack[co->stackTop++] = value;
  return co->frameCount == stopAt;
}

static MsResult msVmPushFrameAt(MsState* L, struct MsCoroutine* co, struct MsFunction* function,
    const struct MsCallArgs* args, bool argsInPlace, int base) {
  struct MsProto* proto = function != NULL ? function->proto : NULL;
  if (proto == NULL || args == NULL || args->posLen < 0
      || (args->posLen > 0 && args->pos == NULL && !argsInPlace)) {
    return msVmRuntimeError(L, "invalid frame arguments");
  }
  int argc = args->posLen;
  struct MsObject** argv = args->pos;
  if (proto->paramCount < 0 || proto->paramCount > 256 || proto->stackSize < 0 || base < 1) {
    return msVmRuntimeError(L, "invalid frame layout");
  }
  int boundCount = proto->paramCount + (proto->hasVarArgs ? 1 : 0) + (proto->hasKwArgs ? 1 : 0);
  if (proto->localCount < boundCount) {
    return msVmRuntimeError(L, "invalid frame layout");
  }

  int64_t windowEnd = (int64_t)base + proto->localCount + proto->stackSize;
  if (windowEnd > MS_VM_STACK_MAX_CAP || windowEnd > INT_MAX) {
    return msVmRuntimeError(L, "stack overflow");
  }
  if (co->frameCount < 0) {
    return msVmRuntimeError(L, "call stack overflow");
  }
  if (co->frameCount >= MS_VM_FRAMES_MAX) {
    return msVmRuntimeError(L, "RecursionError: maximum recursion depth exceeded");
  }
  int64_t argsEnd = (int64_t)base + argc;
  if (argsInPlace) {
    if (co->stack == NULL || co->stackTop < argsEnd) {
      return msVmRuntimeError(L, "invalid in-place arguments");
    }
    argv = co->stack + base;
  }

  MsResult result = msVmEnsureScratch(L, co, boundCount);
  if (result != MS_OK) {
    return result;
  }
  struct MsCallArgs boundArgs = *args;
  boundArgs.pos = argv;
  size_t rootCount = L->gc.rootCount;
  result = msVmRootCallArgs(L, &boundArgs);
  if (result == MS_OK) {
    co->scratchLen = boundCount;
    result = msFunctionBindArgs(L, function, &boundArgs, co->scratch);
    co->scratchLen = 0;
  }
  msVmRootRestore(L, rootCount);
  if (result != MS_OK) {
    return result;
  }
  result = msVmEnsureStack(L, co, (int)windowEnd);
  if (result != MS_OK) {
    return result;
  }
  result = msVmEnsureFrames(L, co, co->frameCount + 1);
  if (result != MS_OK) {
    return result;
  }

  if (!argsInPlace) {
    co->stack[base - 1] = msNewNil(L);
  }
  if (boundCount > 0) {
    memcpy(co->stack + base, co->scratch, (size_t)boundCount * sizeof(*co->scratch));
  }
  for (int i = boundCount; i < proto->localCount; ++i) {
    co->stack[base + i] = msNewNil(L);
  }
  co->stackTop = base + proto->localCount;

  struct MsModule* parentModule = function != NULL && function->module != NULL
      ? function->module
      : co->frameCount > 0 ? co->frames[co->frameCount - 1].module : (struct MsModule*)L->mainModule;
  struct MsCallFrame* frame = &co->frames[co->frameCount++];
  frame->function = function;
  frame->proto = proto;
  frame->module = parentModule;
  frame->pc = 0;
  frame->baseIndex = base;
  frame->upvalues = function->upvalues;
  frame->upvalueCount = function->upvalueCount;
  return MS_OK;
}

static MsResult msVmCallBoundMethod(MsState* L, struct MsCoroutine* co,
    struct MsBoundMethod* method, const struct MsCallArgs* args, struct MsObject** out);

static MsResult msVmInstantiateCType(MsState* L, struct MsCType* type, const struct MsCallArgs* args,
    struct MsObject** out) {
  *out = NULL;
  struct MsObject* instance = msNewCInstance(L, type);
  if (instance == NULL) {
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, instance) != MS_OK) {
    return MS_ERROR_OOM;
  }
  if (type->init == NULL) {
    if (args->posLen != 0 || args->kwLen != 0) {
      msRaiseTypeError(L, "%s() takes no arguments", msStringData(type->name));
    } else {
      *out = instance;
    }
    msVmRootRestore(L, rootDepth);
    return msStateErrorResult(L);
  }
  if (args->posLen == INT_MAX || (size_t)(args->posLen + 1) > SIZE_MAX / sizeof(struct MsObject*)) {
    msVmRootRestore(L, rootDepth);
    return msVmOom(L);
  }
  int positionalCount = args->posLen + 1;
  struct MsObject** positional = msAlloc((size_t)positionalCount * sizeof(*positional));
  if (positional == NULL) {
    msVmRootRestore(L, rootDepth);
    return msVmOom(L);
  }
  positional[0] = instance;
  if (args->posLen > 0) {
    memcpy(positional + 1, args->pos, (size_t)args->posLen * sizeof(*positional));
  }
  struct MsCallArgs initArgs = *args;
  initArgs.pos = positional;
  initArgs.posLen = positionalCount;
  struct MsObject* ignored = NULL;
  MsResult result = msVmInvokeCFunction(L, type->init, &initArgs, &ignored);
  msFree(positional);
  if (result == MS_OK && ignored == NULL) {
    if (msStateErrorResult(L) == MS_OK) {
      msRaiseRuntimeError(L, "C type initializer returned no value");
    }
    result = msStateErrorResult(L);
  }
  if (result == MS_OK) {
    *out = instance;
  }
  msVmRootRestore(L, rootDepth);
  return result;
}

static MsResult msVmInstantiateClass(MsState* L, struct MsCoroutine* co, struct MsClass* klass,
    const struct MsCallArgs* args, int base, struct MsObject** out);

MsResult msVmCallObject(MsState* L, struct MsCoroutine* co, struct MsObject* callable,
    const struct MsCallArgs* args, struct MsObject** out) {
  if (out == NULL) {
    return msVmRuntimeError(L, "null return slot");
  }
  *out = NULL;
  if (msObjectTag(callable) == MS_TYPE_BOUND_METHOD) {
    return msVmCallBoundMethod(L, co, (struct MsBoundMethod*)callable, args, out);
  }
  struct MsCType* cType = msCTypeFromObject(L, callable);
  if (cType != NULL) {
    return msVmInstantiateCType(L, cType, args, out);
  }
  if (msObjectTag(callable) == MS_TYPE_CLASS && msClassIsUserDefined(L, callable)) {
    return msVmInstantiateClass(L, co, (struct MsClass*)callable, args, 0, out);
  }
  if (msObjectTag(callable) == MS_TYPE_C_FUNCTION) {
    MsResult result = msVmInvokeCFunction(L, msAsCFunction(callable), args, out);
    if (result == MS_OK && *out == NULL) {
      if (msStateErrorResult(L) == MS_OK) {
        return msVmRuntimeError(L, "C function returned no value");
      }
      return msStateErrorResult(L);
    }
    return result;
  }
  if (msObjectTag(callable) == MS_TYPE_INSTANCE) {
    struct MsBoundMethod method = {
      .receiver = callable,
      .callable = msMagicFind(L, callable, MS_MAGIC_CALL),
    };
    if (method.callable != NULL) {
      return msVmCallBoundMethod(L, co, &method, args, out);
    }
  }
  if (msObjectTag(callable) != MS_TYPE_FUNCTION) {
    const struct MsString* typeName = msHeapType(&L->heap, msObjectTag(callable))->name;
    msRaiseTypeError(L, "'%s' object is not callable", msStringData(typeName));
    return msStateErrorResult(L);
  }
  struct MsFunction* function = (struct MsFunction*)callable;
  if (function->proto != NULL && function->proto->isAsync) {
    return msVmRuntimeError(L, "RuntimeError: async call requires the scheduler (v0.3)");
  }
  int entryFrames = co->frameCount;
  int entryTop = co->stackTop;
  MsResult result = msVmPushFrameAt(L, co, function, args, false, entryTop + 1);
  if (result != MS_OK) {
    return result;
  }
  result = msVmRun(L, co, entryFrames);
  if (result != MS_OK) {
    co->frameCount = entryFrames;
    co->stackTop = entryTop;
    return result;
  }
  *out = co->stack[entryTop];
  co->stackTop = entryTop;
  return MS_OK;
}

static MsResult msVmCallBoundMethod(MsState* L, struct MsCoroutine* co,
    struct MsBoundMethod* method, const struct MsCallArgs* args, struct MsObject** out) {
  if (args->posLen == INT_MAX || (size_t)(args->posLen + 1) > SIZE_MAX / sizeof(struct MsObject*)) {
    return msVmOom(L);
  }
  int positionalCount = args->posLen + 1;
  struct MsObject** positional = msAlloc((size_t)positionalCount * sizeof(*positional));
  if (positional == NULL) {
    return msVmOom(L);
  }
  positional[0] = method->receiver;
  if (args->posLen > 0) {
    memcpy(positional + 1, args->pos, (size_t)args->posLen * sizeof(*positional));
  }
  struct MsCallArgs boundArgs = *args;
  boundArgs.pos = positional;
  boundArgs.posLen = positionalCount;
  MsResult result = msVmCallObject(L, co, method->callable, &boundArgs, out);
  msFree(positional);
  return result;
}

static MsResult msVmTailCallBoundFunction(MsState* L, struct MsCoroutine* co,
    struct MsBoundMethod* method, const struct MsCallArgs* args) {
  struct MsFunction* function = (struct MsFunction*)method->callable;
  if (function->proto != NULL && function->proto->isAsync) {
    return msVmRuntimeError(L, "RuntimeError: async call requires the scheduler (v0.3)");
  }
  if (args->posLen == INT_MAX || (size_t)(args->posLen + 1) > SIZE_MAX / sizeof(struct MsObject*)) {
    return msVmOom(L);
  }
  int positionalCount = args->posLen + 1;
  struct MsObject** positional = msAlloc((size_t)positionalCount * sizeof(*positional));
  if (positional == NULL) {
    return msVmOom(L);
  }
  positional[0] = method->receiver;
  if (args->posLen > 0) {
    memcpy(positional + 1, args->pos, (size_t)args->posLen * sizeof(*positional));
  }
  struct MsCallArgs boundArgs = *args;
  boundArgs.pos = positional;
  boundArgs.posLen = positionalCount;
  MsResult result = msVmTailCallFunctionAt(L, co, function, &boundArgs);
  msFree(positional);
  return result;
}

static MsResult msVmInstantiateClass(MsState* L, struct MsCoroutine* co, struct MsClass* klass,
    const struct MsCallArgs* args, int base, struct MsObject** out) {
  bool isException = msExceptionIsExceptionClass(L, klass);
  struct MsObject* init = msClassFindMethod(klass, L->initName);
  if (isException && init == NULL) {
    return msExceptionInstantiate(L, klass, args, out);
  }
  struct MsObject* instance = isException
      ? (struct MsObject*)msExceptionNew(L, klass, msHeapNil(&L->heap))
      : msNewInstance(L, klass);
  if (instance == NULL) {
    return msStateErrorResult(L);
  }
  if (base > 0) {
    co->stack[base - 1] = instance;
  }
  size_t rootDepth = L->gc.rootCount;
  if (msVmRootPush(L, instance) != MS_OK) {
    return msStateErrorResult(L);
  }
  if (init == NULL) {
    MsResult result = MS_OK;
    if (args->posLen != 0 || args->kwLen != 0) {
      msRaiseTypeError(L, "%s() takes no arguments", msStringData(klass->type.name));
      result = msStateErrorResult(L);
    } else {
      *out = instance;
    }
    msVmRootRestore(L, rootDepth);
    return result;
  }
  if (args->posLen == INT_MAX || (size_t)(args->posLen + 1) > SIZE_MAX / sizeof(struct MsObject*)) {
    msVmRootRestore(L, rootDepth);
    return msVmOom(L);
  }
  int positionalCount = args->posLen + 1;
  struct MsObject** positional = msAlloc((size_t)positionalCount * sizeof(*positional));
  if (positional == NULL) {
    msVmRootRestore(L, rootDepth);
    return msVmOom(L);
  }
  positional[0] = instance;
  if (args->posLen > 0) {
    memcpy(positional + 1, args->pos, (size_t)args->posLen * sizeof(*positional));
  }
  struct MsCallArgs initArgs = *args;
  initArgs.pos = positional;
  initArgs.posLen = positionalCount;
  struct MsObject* ignored = NULL;
  MsResult result = msVmCallObject(L, co, init, &initArgs, &ignored);
  msFree(positional);
  if (result == MS_OK) {
    *out = instance;
  }
  msVmRootRestore(L, rootDepth);
  return result;
}

static void msVmDiscardFrames(struct MsCoroutine* co, int stopAt) {
  while (co->frameCount > stopAt) {
    struct MsCallFrame* frame = &co->frames[co->frameCount - 1];
    msUpvalueClose(co, co->stack + frame->baseIndex);
    --co->frameCount;
  }
}

void msCoroutineInit(struct MsCoroutine* co) {
  memset(co, 0, sizeof(*co));
}

void msCoroutineDestroy(struct MsCoroutine* co) {
  msVmDiscardFrames(co, 0);
  MS_ASSERT(co->openUpvalues == NULL);
  msFree(co->frames);
  msFree(co->stack);
  msFree(co->scratch);
  memset(co, 0, sizeof(*co));
}

MsResult msVmPushFrame(MsState* L, struct MsCoroutine* co, struct MsProto* proto,
    int argc, struct MsObject** argv) {
  if (co->stackTop < 0 || co->stackTop == INT_MAX) {
    return msVmRuntimeError(L, "stack overflow");
  }
  struct MsFunction function;
  memset(&function, 0, sizeof(function));
  function.proto = proto;
  struct MsCallArgs args = {.pos = argv, .posLen = argc};
  MsResult result = msVmPushFrameAt(L, co, &function, &args, false, co->stackTop + 1);
  if (result == MS_OK) {
    co->frames[co->frameCount - 1].function = NULL;
  }
  return result;
}

static bool msVmCanPush(const struct MsCoroutine* co, const struct MsCallFrame* frame, int windowEnd) {
  return co->stackTop >= frame->baseIndex + frame->proto->localCount && co->stackTop < windowEnd;
}

static bool msVmCanPop(const struct MsCoroutine* co, const struct MsCallFrame* frame) {
  return co->stackTop > frame->baseIndex + frame->proto->localCount;
}

static bool msVmCheckedMul(int64_t lhs, int64_t rhs, int64_t* out) {
  if (lhs == 0 || rhs == 0) {
    *out = 0;
    return true;
  }
  if (lhs == -1) {
    if (rhs == INT64_MIN) {
      return false;
    }
    *out = -rhs;
    return true;
  }
  if (rhs == -1) {
    if (lhs == INT64_MIN) {
      return false;
    }
    *out = -lhs;
    return true;
  }
  if ((lhs > 0 && rhs > 0 && lhs > INT64_MAX / rhs)
      || (lhs > 0 && rhs < 0 && rhs < INT64_MIN / lhs)
      || (lhs < 0 && rhs > 0 && lhs < INT64_MIN / rhs)
      || (lhs < 0 && rhs < 0 && lhs < INT64_MAX / rhs)) {
    return false;
  }
  *out = lhs * rhs;
  return true;
}

static bool msVmIsNumeric(const struct MsObject* value) {
  return msObjectTag(value) == MS_TYPE_FLOAT
      || (msObjectTag(value) == MS_TYPE_INT && msIntIsWord(value));
}

static double msVmNumericValue(const struct MsObject* value) {
  return msObjectTag(value) == MS_TYPE_INT
      ? (double)msIntWordValue(value)
      : msFloatValue(value);
}

struct MsObject* msVmBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs, struct MsObject* rhs) {
  if (msObjectTag(lhs) == MS_TYPE_INT && msObjectTag(rhs) == MS_TYPE_INT
      && msIntIsWord(lhs) && msIntIsWord(rhs)) {
    int64_t lhsValue = msIntWordValue(lhs);
    int64_t rhsValue = msIntWordValue(rhs);
    int64_t result;
    switch (op) {
      case MS_OP_ADD:
        if ((rhsValue > 0 && lhsValue > INT64_MAX - rhsValue)
            || (rhsValue < 0 && lhsValue < INT64_MIN - rhsValue)) {
          break;
        }
        return msNewInt(L, lhsValue + rhsValue);
      case MS_OP_SUB:
        if ((rhsValue > 0 && lhsValue < INT64_MIN + rhsValue)
            || (rhsValue < 0 && lhsValue > INT64_MAX + rhsValue)) {
          break;
        }
        return msNewInt(L, lhsValue - rhsValue);
      case MS_OP_MUL:
        if (!msVmCheckedMul(lhsValue, rhsValue, &result)) {
          break;
        }
        return msNewInt(L, result);
      case MS_OP_DIV:
        if (rhsValue == 0) {
          break;
        }
        return msNewFloat(L, (double)lhsValue / (double)rhsValue);
      case MS_OP_FLOORDIV:
      case MS_OP_MOD:
        if (rhsValue == 0 || (lhsValue == INT64_MIN && rhsValue == -1)) {
          break;
        }
        result = op == MS_OP_FLOORDIV ? lhsValue / rhsValue : lhsValue % rhsValue;
        int64_t remainder = lhsValue % rhsValue;
        if (remainder != 0 && ((lhsValue < 0) != (rhsValue < 0))) {
          result += op == MS_OP_FLOORDIV ? -1 : rhsValue;
        }
        return msNewInt(L, result);
      case MS_OP_POW:
        if (rhsValue < 0) {
          return msNewFloat(L, pow((double)lhsValue, (double)rhsValue));
        }
        result = 1;
        int64_t base = lhsValue;
        uint64_t exponent = (uint64_t)rhsValue;
        while (exponent != 0) {
          if ((exponent & 1) != 0 && !msVmCheckedMul(result, base, &result)) {
            return msObjectBinaryOp(L, op, lhs, rhs);
          }
          exponent >>= 1;
          if (exponent != 0 && !msVmCheckedMul(base, base, &base)) {
            return msObjectBinaryOp(L, op, lhs, rhs);
          }
        }
        return msNewInt(L, result);
      case MS_OP_BITAND:
        return msNewInt(L, lhsValue & rhsValue);
      case MS_OP_BITOR:
        return msNewInt(L, lhsValue | rhsValue);
      case MS_OP_BITXOR:
        return msNewInt(L, lhsValue ^ rhsValue);
      case MS_OP_SHL:
      case MS_OP_SHR:
        if (rhsValue < 0 || rhsValue >= 64) {
          break;
        }
        if (op == MS_OP_SHR) {
          unsigned int count = (unsigned int)rhsValue;
          result = lhsValue >= 0
              ? (int64_t)((uint64_t)lhsValue >> count)
              : -1 - (int64_t)((~(uint64_t)lhsValue) >> count);
          return msNewInt(L, result);
        }
        if (rhsValue == 63) {
          if (lhsValue == 0) {
            return msNewInt(L, 0);
          }
          if (lhsValue == -1) {
            return msNewInt(L, INT64_MIN);
          }
          break;
        }
        int64_t factor = (int64_t)(UINT64_C(1) << (unsigned int)rhsValue);
        if (!msVmCheckedMul(lhsValue, factor, &result)) {
          break;
        }
        return msNewInt(L, result);
      default:
        return msObjectBinaryOp(L, op, lhs, rhs);
    }
    return msObjectBinaryOp(L, op, lhs, rhs);
  }

  if (msVmIsNumeric(lhs) && msVmIsNumeric(rhs)
      && (op == MS_OP_ADD || op == MS_OP_SUB || op == MS_OP_MUL || op == MS_OP_DIV || op == MS_OP_POW)) {
    double lhsValue = msVmNumericValue(lhs);
    double rhsValue = msVmNumericValue(rhs);
    if (op == MS_OP_DIV && rhsValue == 0.0) {
      msRaiseRuntimeError(L, "division by zero");
      return NULL;
    }
    double result;
    switch (op) {
      case MS_OP_ADD:
        result = lhsValue + rhsValue;
        break;
      case MS_OP_SUB:
        result = lhsValue - rhsValue;
        break;
      case MS_OP_MUL:
        result = lhsValue * rhsValue;
        break;
      case MS_OP_DIV:
        result = lhsValue / rhsValue;
        break;
      case MS_OP_POW:
        result = pow(lhsValue, rhsValue);
        break;
      default:
        return msObjectBinaryOp(L, op, lhs, rhs);
    }
    return msNewFloat(L, result);
  }
  return msObjectBinaryOp(L, op, lhs, rhs);
}

static struct MsObject* msVmUnaryOp(MsState* L, MsOpCode op, struct MsObject* operand) {
  if (msObjectTag(operand) == MS_TYPE_INT && msIntIsWord(operand)) {
    int64_t value = msIntWordValue(operand);
    if (op == MS_OP_NEG && value != INT64_MIN) {
      return msNewInt(L, -value);
    }
    if (op == MS_OP_INVERT) {
      return msNewInt(L, ~value);
    }
  }
  if (msObjectTag(operand) == MS_TYPE_FLOAT && op == MS_OP_NEG) {
    return msNewFloat(L, -msFloatValue(operand));
  }
  return msObjectUnaryOp(L, op, operand);
}

static bool msVmComparisonFromOrder(MsOpCode op, int order) {
  switch (op) {
    case MS_OP_EQ:
      return order == 0;
    case MS_OP_NE:
      return order != 0;
    case MS_OP_LT:
      return order == -1;
    case MS_OP_LE:
      return order == -1 || order == 0;
    case MS_OP_GT:
      return order == 1;
    case MS_OP_GE:
      return order == 1 || order == 0;
    default:
      return false;
  }
}

static bool msVmCompareNumeric(MsOpCode op, const struct MsObject* lhs, const struct MsObject* rhs) {
  int order = MS_OBJECT_COMPARE_UNORDERED;
  if (!msObjectCompare(lhs, rhs, &order)) {
    return false;
  }
  return msVmComparisonFromOrder(op, order);
}

static struct MsUpvalue** msVmAssembleUpvalues(MsState* L, struct MsCoroutine* co,
    const struct MsCallFrame* frame, const struct MsProto* proto, MsResult* result) {
  *result = MS_OK;
  int count = proto->upvalueCount;
  if (count < 0 || count > 256 || (count > 0 && proto->upvalueDescs == NULL)) {
    *result = msVmErrorAt(L, frame, "invalid function upvalue metadata");
    return NULL;
  }
  if (count == 0) {
    return NULL;
  }
  if ((size_t)count > SIZE_MAX / sizeof(struct MsUpvalue*)) {
    *result = msVmOom(L);
    return NULL;
  }
  struct MsUpvalue** upvalues = msAlloc((size_t)count * sizeof(*upvalues));
  if (upvalues == NULL) {
    *result = msVmOom(L);
    return NULL;
  }
  int i = 0;
  for (; i < count; ++i) {
    struct MsUpvalueDesc desc = proto->upvalueDescs[i];
    if (desc.inStack == 1) {
      if (desc.index >= frame->proto->localCount) {
        *result = msVmErrorAt(L, frame, "upvalue local index out of bounds");
        break;
      }
      upvalues[i] = msUpvalueCapture(L, co, co->stack + frame->baseIndex + desc.index);
      if (upvalues[i] == NULL) {
        *result = msVmOom(L);
        break;
      }
    } else if (desc.inStack == 0) {
      if (desc.index >= frame->upvalueCount || frame->upvalues == NULL
          || frame->upvalues[desc.index] == NULL) {
        *result = msVmErrorAt(L, frame, "upvalue parent index out of bounds");
        break;
      }
      upvalues[i] = msUpvalueRef(frame->upvalues[desc.index]);
    } else {
      *result = msVmErrorAt(L, frame, "invalid upvalue descriptor");
      break;
    }
  }
  if (*result != MS_OK) {
    // The frame is aborting; close first so releasing a sole reference cannot free an open node.
    msUpvalueClose(co, co->stack + frame->baseIndex);
    for (int j = 0; j < i; ++j) {
      msUpvalueUnref(upvalues[j]);
    }
    msFree(upvalues);
    return NULL;
  }
  return upvalues;
}

static MsResult msVmCompare(MsState* L, struct MsCoroutine* co, const struct MsCallFrame* frame,
    MsOpCode op, bool* out) {
  if (co->stackTop < frame->baseIndex + frame->proto->localCount + 2) {
    return msVmErrorAt(L, frame, "evaluation stack underflow");
  }
  struct MsObject* rhs = co->stack[co->stackTop - 1];
  struct MsObject* lhs = co->stack[co->stackTop - 2];
  if (op == MS_OP_IS) {
    co->stackTop -= 2;
    *out = lhs == rhs;
    return MS_OK;
  }
  bool lhsNumeric = msObjectTag(lhs) == MS_TYPE_INT || msObjectTag(lhs) == MS_TYPE_FLOAT;
  bool rhsNumeric = msObjectTag(rhs) == MS_TYPE_INT || msObjectTag(rhs) == MS_TYPE_FLOAT;
  if (op >= MS_OP_EQ && op <= MS_OP_GE && lhsNumeric && rhsNumeric) {
    co->stackTop -= 2;
    *out = msVmCompareNumeric(op, lhs, rhs);
    return MS_OK;
  }
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, lhs);
  if (result == MS_OK) {
    result = msVmRootPush(L, rhs);
  }
  if (result != MS_OK) {
    msVmRootRestore(L, rootDepth);
    return result;
  }
  co->stackTop -= 2;
  if (op == MS_OP_IN && msObjectTag(rhs) == MS_TYPE_LIST) {
    *out = msListContains(L, (struct MsList*)rhs, lhs);
  } else if (op == MS_OP_IN && msObjectTag(rhs) == MS_TYPE_DICT) {
    *out = msDictContainsKey(L, (struct MsDict*)rhs, lhs);
  } else {
    struct MsObject* value = msObjectBinaryOp(L, op, lhs, rhs);
    if (value != NULL) {
      *out = msBoolValue(value);
    }
  }
  if (msStateErrorResult(L) != MS_OK) {
    result = msVmPropagatedErrorAt(L, &co->frames[co->frameCount - 1]);
  }
  msVmRootRestore(L, rootDepth);
  return result;
}

static struct MsObject* msVmStringGet(MsState* L, struct MsString* string, int64_t index) {
  int64_t length = (int64_t)msUtf8RuneCount(msStringData(string), msStringByteLen(string));
  int64_t normalized = 0;
  if (!msListNormalizeIndex(length, index, &normalized)) {
    msRaiseRuntimeError(L, "IndexError: string index out of range");
    return NULL;
  }
  size_t offset = msUtf8RuneToByteIndex(msStringData(string), msStringByteLen(string), (size_t)normalized);
  uint32_t rune = 0;
  int consumed = msUtf8DecodeRune(msStringData(string) + offset, msStringByteLen(string) - offset, &rune);
  if (consumed <= 0) {
    msRaiseRuntimeError(L, "invalid UTF-8 in string index");
    return NULL;
  }
  struct MsString* character = msStringNew(&L->heap, msStringData(string) + offset, (size_t)consumed);
  if (character == NULL) {
    msStateSetOom(L);
    return NULL;
  }
  return (struct MsObject*)character;
}

static MsResult msVmUnpack(MsState* L, struct MsCoroutine* co, struct MsCallFrame* frame,
    int count, int star, int windowEnd) {
  if (count < 1 || (star != MS_UNPACK_NO_STAR && (star < 0 || star >= count))
      || !msVmCanPop(co, frame)) {
    return msVmErrorAt(L, frame, "invalid unpack instruction");
  }
  int sourceIndex = co->stackTop - 1;
  if (sourceIndex + count >= windowEnd) {
    return msVmErrorAt(L, frame, "invalid unpack instruction");
  }
  struct MsObject* source = co->stack[sourceIndex];
  MsObjTag sourceTag = msObjectTag(source);
  int64_t sourceLength = sourceTag == MS_TYPE_LIST ? msListLen((struct MsList*)source)
      : sourceTag == MS_TYPE_RANGE ? msRangeLen((struct MsRange*)source) : -1;
  if (sourceTag != MS_TYPE_LIST && sourceTag != MS_TYPE_DICT && sourceTag != MS_TYPE_STRING
      && sourceTag != MS_TYPE_RANGE && sourceTag != MS_TYPE_ITERATOR && sourceTag != MS_TYPE_INSTANCE) {
    const struct MsString* typeName = msHeapType(&L->heap, sourceTag)->name;
    msRaiseTypeError(L, "cannot unpack non-list '%s'", msStringData(typeName));
    return msVmPropagatedErrorAt(L, frame);
  }
  struct MsObject* iterator = NULL;
  MsResult result = msIterGetIter(L, source, &iterator);
  frame = &co->frames[co->frameCount - 1];
  if (result != MS_OK) {
    return msVmPropagatedErrorAt(L, frame);
  }
  co->stack[sourceIndex] = iterator;
  co->stackTop = sourceIndex + 1;
  size_t rootDepth = L->gc.rootCount;

  if (star == MS_UNPACK_NO_STAR) {
    for (int i = 0; i < count; ++i) {
      struct MsObject* value = NULL;
      bool hasValue = false;
      result = msIterNext(L, co->stack[sourceIndex], &value, &hasValue);
      if (result == MS_OK && !hasValue) {
        if (sourceLength >= 0) {
          msRaiseValueError(L, "expected %d values to unpack, got %lld", count,
              (long long)sourceLength);
        } else {
          msRaiseValueError(L, "not enough values to unpack");
        }
        result = msStateErrorResult(L);
      }
      if (result != MS_OK) {
        break;
      }
      co->stack[sourceIndex + i + 1] = value;
      co->stackTop = sourceIndex + i + 2;
    }
    if (result == MS_OK) {
      struct MsObject* extra = NULL;
      bool hasExtra = false;
      result = msIterNext(L, co->stack[sourceIndex], &extra, &hasExtra);
      if (result == MS_OK && hasExtra) {
        if (sourceLength >= 0) {
          msRaiseValueError(L, "expected %d values to unpack, got %lld", count,
              (long long)sourceLength);
        } else {
          msRaiseValueError(L, "too many values to unpack");
        }
        result = msStateErrorResult(L);
      }
    }
  } else {
    struct MsObject* collected = msNewList(L, 0);
    if (collected == NULL) {
      result = MS_ERROR_OOM;
    } else {
      result = msVmRootPush(L, collected);
    }
    while (result == MS_OK) {
      struct MsObject* value = NULL;
      bool hasValue = false;
      result = msIterNext(L, co->stack[sourceIndex], &value, &hasValue);
      if (result != MS_OK || !hasValue) {
        break;
      }
      result = msVmRootPush(L, value);
      if (result == MS_OK) {
        result = msListAppendValue(L, (struct MsList*)collected, value);
        msVmRootPop(L);
      }
    }
    if (result == MS_OK) {
      int64_t length = msListLen((struct MsList*)collected);
      if (length < count - 1) {
        msRaiseValueError(L, "expected at least %d values to unpack, got %lld", count - 1,
            (long long)length);
        result = msStateErrorResult(L);
      } else {
        co->stack[sourceIndex] = collected;
        co->stackTop = sourceIndex + 1;
        int64_t middleLen = length - (count - 1);
        for (int i = 0; i < count && result == MS_OK; ++i) {
          if (i == star) {
            struct MsObject* middle = msNewList(L, middleLen);
            if (middle == NULL) {
              result = MS_ERROR_OOM;
              break;
            }
            co->stack[sourceIndex + i + 1] = middle;
            co->stackTop = sourceIndex + i + 2;
            for (int64_t j = 0; j < middleLen && result == MS_OK; ++j) {
              result = msListAppendValue(L, (struct MsList*)middle,
                  ((struct MsList*)collected)->items[star + j]);
            }
          } else {
            int64_t index = i > star ? length - (count - i) : i;
            co->stack[sourceIndex + i + 1] = ((struct MsList*)collected)->items[index];
            co->stackTop = sourceIndex + i + 2;
          }
        }
      }
    }
  }

  msVmRestoreRoots(L, rootDepth);
  if (result != MS_OK) {
    co->stackTop = sourceIndex;
    return msVmPropagatedErrorAt(L, &co->frames[co->frameCount - 1]);
  }
  co->stack[sourceIndex] = co->stack[sourceIndex + 1];
  for (int i = 1; i < count; ++i) {
    co->stack[sourceIndex + i] = co->stack[sourceIndex + i + 1];
  }
  co->stackTop = sourceIndex + count;
  return MS_OK;
}

static MsResult msVmPrintExpr(MsState* L, struct MsCoroutine* co, int frameIndex) {
  const struct MsCallFrame* frame = &co->frames[frameIndex];
  if (!msVmCanPop(co, frame)) {
    return msVmErrorAt(L, frame, "evaluation stack underflow");
  }
  struct MsObject* value = co->stack[co->stackTop - 1];
  if (msObjectTag(value) == MS_TYPE_NIL) {
    --co->stackTop;
    return MS_OK;
  }

  struct MsString* name = msStringFromCStr(&L->heap, "_");
  if (name == NULL) {
    msStateSetOom(L);
    --co->stackTop;
    return MS_ERROR_OOM;
  }
  MsResult result = msVmRootPush(L, (struct MsObject*)name);
  if (result != MS_OK) {
    --co->stackTop;
    return msVmPropagatedErrorAt(L, frame);
  }
  struct MsObject* text = msObjectStr(L, value);
  frame = &co->frames[frameIndex];
  if (text == NULL) {
    msVmRootPop(L);
    --co->stackTop;
    return msVmPropagatedErrorAt(L, frame);
  }
  result = msVmRootPush(L, text);
  if (result != MS_OK) {
    msVmRootPop(L);
    --co->stackTop;
    return msVmPropagatedErrorAt(L, frame);
  }

  result = msStateSetGlobal(L, name, value);
  if (result == MS_OK) {
    const struct MsString* string = (const struct MsString*)text;
    size_t len = msStringByteLen(string);
    if ((len > 0 && fwrite(msStringData(string), 1, len, stdout) != len)
        || fputc('\n', stdout) == EOF) {
      result = msVmErrorAt(L, frame, "failed to write expression result");
    }
  }
  msVmRootPop(L);
  msVmRootPop(L);
  --co->stackTop;
  return result == MS_OK ? MS_OK : msVmPropagatedErrorAt(L, frame);
}

static MsResult msVmFormatValue(MsState* L, struct MsCoroutine* co, int frameIndex) {
  struct MsCallFrame* frame = &co->frames[frameIndex];
  int evaluationBase = frame->baseIndex + frame->proto->localCount;
  if (co->stackTop - evaluationBase < 2) {
    return msVmErrorAt(L, frame, "evaluation stack underflow");
  }
  struct MsObject* value = co->stack[co->stackTop - 2];
  struct MsObject* specObject = co->stack[co->stackTop - 1];
  MS_ASSERT(msObjectTag(specObject) == MS_TYPE_NIL || msObjectTag(specObject) == MS_TYPE_STRING);
  if (msObjectTag(specObject) != MS_TYPE_NIL && msObjectTag(specObject) != MS_TYPE_STRING) {
    return msVmErrorAt(L, frame, "format specification must be a string or nil");
  }
  struct MsFormatSpec spec;
  msFormatSpecInit(&spec);
  if (msObjectTag(specObject) == MS_TYPE_STRING) {
    struct MsString* text = (struct MsString*)specObject;
    size_t errAt = 0;
    if (msFormatParsePySpec(msStringData(text), msStringByteLen(text), &spec, &errAt) != MS_OK) {
      msRaiseValueError(L, "invalid format specification at byte %zu", errAt);
      return msVmPropagatedErrorAt(L, frame);
    }
  }
  MsObjTag valueTag = msObjectTag(value);
  bool numeric = valueTag == MS_TYPE_INT || valueTag == MS_TYPE_BOOL || valueTag == MS_TYPE_FLOAT;
  if (spec.zeroPad && !numeric) {
    msRaiseValueError(L, "zero padding is invalid for non-numeric formatting");
    return msVmPropagatedErrorAt(L, frame);
  }
  struct MsStrBuf out;
  msStrBufInit(&out);
  MsResult result = msFormatValue(L, value, &spec, &out);
  frame = &co->frames[co->frameCount - 1];
  struct MsString* text = NULL;
  if (result == MS_OK) {
    text = msStringNew(&L->heap, out.data, out.len);
    if (text == NULL) {
      msStateSetOom(L);
      result = MS_ERROR_OOM;
    }
  }
  msStrBufFree(&out);
  if (result != MS_OK) {
    return result == MS_ERROR_OOM ? result : msVmPropagatedErrorAt(L, frame);
  }
  co->stackTop -= 2;
  co->stack[co->stackTop++] = (struct MsObject*)text;
  return MS_OK;
}

static MsResult msVmBuildString(MsState* L, struct MsCoroutine* co, int frameIndex, uint16_t count) {
  struct MsCallFrame* frame = &co->frames[frameIndex];
  int evaluationBase = frame->baseIndex + frame->proto->localCount;
  if (co->stackTop - evaluationBase < (int)count) {
    return msVmErrorAt(L, frame, "evaluation stack underflow");
  }
  int windowEnd = evaluationBase + frame->proto->stackSize;
  if (count == 0 && !msVmCanPush(co, frame, windowEnd)) {
    return msVmErrorAt(L, frame, "evaluation stack overflow");
  }
  int base = co->stackTop - (int)count;
  size_t total = 0;
  for (uint16_t i = 0; i < count; ++i) {
    struct MsObject* part = co->stack[base + i];
    MS_ASSERT(msObjectTag(part) == MS_TYPE_STRING);
    if (msObjectTag(part) != MS_TYPE_STRING) {
      return msVmErrorAt(L, frame, "string join requires string segments");
    }
    size_t len = msStringByteLen((struct MsString*)part);
    if (total > SIZE_MAX - len) {
      return msVmErrorAt(L, frame, "string join result is too large");
    }
    total += len;
  }
  char* joined = total > 0 ? (char*)msAlloc(total) : NULL;
  if (total > 0 && joined == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  size_t offset = 0;
  for (uint16_t i = 0; i < count; ++i) {
    struct MsString* part = (struct MsString*)co->stack[base + i];
    size_t len = msStringByteLen(part);
    if (len == 0) {
      continue;
    }
    memcpy(joined + offset, msStringData(part), len);
    offset += len;
  }
  struct MsString* result = msStringNew(&L->heap, joined != NULL ? joined : "", total);
  msFree(joined);
  if (result == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  co->stackTop = base;
  co->stack[co->stackTop++] = (struct MsObject*)result;
  return MS_OK;
}

static MsResult msVmImport(MsState* L, const struct MsCallFrame* frame, struct MsString* path,
    struct MsObject** outModule) {
  const char* sourceFile = frame->proto->sourceFile == NULL ? NULL : msStringData(frame->proto->sourceFile);
  char* importerDir = NULL;
  if (sourceFile != NULL && sourceFile[0] != '<' && strcmp(sourceFile, "-e") != 0) {
    importerDir = msPathDirName(sourceFile);
    if (importerDir == NULL) {
      msStateSetOom(L);
      return msStateErrorResult(L);
    }
  }
  MsResult result = msModulesImportPathFrom(L, msStringData(path), importerDir, outModule);
  msFree(importerDir);
  return result;
}

MsResult msVmRun(MsState* L, struct MsCoroutine* co, int stopAt) {
  int entryFrames = co->frameCount;
  int entryTop = co->stackTop;
  if (stopAt < 0 || stopAt > entryFrames) {
    return msVmRuntimeError(L, "invalid stop depth");
  }
  if (stopAt == entryFrames) {
    return MS_OK;
  }

  while (co->frameCount > stopAt) {
    struct MsCallFrame* frame = &co->frames[co->frameCount - 1];
    if (frame->proto == NULL || frame->proto->code == NULL
        || frame->pc < 0 || frame->pc >= frame->proto->codeLen) {
      MsResult result = msVmErrorAt(L, frame, "instruction pointer out of bounds");
      msVmDiscardFrames(co, stopAt);
      co->stackTop = entryTop;
      return result;
    }

    uint32_t instr = frame->proto->code[frame->pc++];
    int windowEnd = frame->baseIndex + frame->proto->localCount + frame->proto->stackSize;
    MsResult result = MS_OK;
    switch ((int)msOpDecodeOp(instr)) {
      case MS_OP_NOP:
        break;
      case MS_OP_LOAD_CONST: {
        struct MsObject* constant = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (constant == NULL) {
          break;
        }
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        co->stack[co->stackTop++] = constant;
        break;
      }
      case MS_OP_LOAD_NIL:
      case MS_OP_LOAD_TRUE:
      case MS_OP_LOAD_FALSE:
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        if (msOpDecodeOp(instr) == MS_OP_LOAD_NIL) {
          co->stack[co->stackTop++] = msNewNil(L);
        } else {
          co->stack[co->stackTop++] = msNewBool(L, msOpDecodeOp(instr) == MS_OP_LOAD_TRUE);
        }
        break;
      case MS_OP_MOVE: {
        int destination = msOpDecodeA(instr);
        int source = msOpDecodeBx(instr);
        if (destination >= frame->proto->localCount || source >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "local index out of bounds");
          break;
        }
        co->stack[frame->baseIndex + destination] = co->stack[frame->baseIndex + source];
        break;
      }
      case MS_OP_LOAD_LOCAL: {
        int slot = msOpDecodeA(instr);
        if (slot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "local index out of bounds");
          break;
        }
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        co->stack[co->stackTop++] = co->stack[frame->baseIndex + slot];
        break;
      }
      case MS_OP_STORE_LOCAL: {
        int slot = msOpDecodeA(instr);
        if (slot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "local index out of bounds");
          break;
        }
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        co->stack[frame->baseIndex + slot] = co->stack[--co->stackTop];
        break;
      }
      case MS_OP_LOAD_UPVAL: {
        int index = msOpDecodeA(instr);
        if (index >= frame->upvalueCount || frame->upvalues == NULL
            || frame->upvalues[index] == NULL || frame->upvalues[index]->location == NULL) {
          result = msVmErrorAt(L, frame, "upvalue index out of bounds");
          break;
        }
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        co->stack[co->stackTop++] = *frame->upvalues[index]->location;
        break;
      }
      case MS_OP_STORE_UPVAL: {
        int index = msOpDecodeA(instr);
        if (index >= frame->upvalueCount || frame->upvalues == NULL
            || frame->upvalues[index] == NULL || frame->upvalues[index]->location == NULL) {
          result = msVmErrorAt(L, frame, "upvalue index out of bounds");
          break;
        }
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        *frame->upvalues[index]->location = co->stack[--co->stackTop];
        break;
      }
      case MS_OP_CLOSE_UPVALS: {
        int slot = msOpDecodeA(instr);
        if (slot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "local index out of bounds");
          break;
        }
        msUpvalueClose(co, co->stack + frame->baseIndex + slot);
        break;
      }
      case MS_OP_LOAD_GLOBAL: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING) {
          result = msVmErrorAt(L, frame, "invalid global name");
          break;
        }
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        const struct MsString* name = (const struct MsString*)nameObject;
        struct MsObject* value = NULL;
        if (frame->module != NULL) {
          value = msDictGetValue(L, frame->module->attrs, nameObject);
        }
        if (value == NULL) {
          value = msStateGetGlobal(L, name);
        }
        if (value == NULL) {
          result = msVmUndefinedGlobalAt(L, frame, name);
          break;
        }
        co->stack[co->stackTop++] = value;
        break;
      }
      case MS_OP_STORE_GLOBAL: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING) {
          result = msVmErrorAt(L, frame, "invalid global name");
          break;
        }
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* value = co->stack[co->stackTop - 1];
        if (frame->module != NULL) {
          result = msDictSetValue(L, frame->module->attrs, nameObject, value);
        } else {
          result = msStateSetGlobal(L, (const struct MsString*)nameObject, value);
        }
        if (result == MS_OK) {
          --co->stackTop;
        }
        break;
      }
      case MS_OP_IMPORT:
      case MS_OP_IMPORT_FROM: {
        struct MsObject* pathObject = msVmConstAt(L, frame, msOpDecodeA(instr), &result);
        if (pathObject == NULL) {
          break;
        }
        if (msObjectTag(pathObject) != MS_TYPE_STRING) {
          result = msVmErrorAt(L, frame, "invalid import path");
          break;
        }
        struct MsObject* module = NULL;
        result = msVmImport(L, frame, (struct MsString*)pathObject, &module);
        frame = &co->frames[co->frameCount - 1];
        windowEnd = frame->baseIndex + frame->proto->localCount + frame->proto->stackSize;
        if (result != MS_OK) {
          break;
        }
        if (msOpDecodeOp(instr) == MS_OP_IMPORT) {
          if (!msVmCanPush(co, frame, windowEnd)) {
            result = msVmErrorAt(L, frame, "evaluation stack overflow");
            break;
          }
          co->stack[co->stackTop++] = module;
          break;
        }
        struct MsObject* namesObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (namesObject == NULL) {
          break;
        }
        if (msObjectTag(namesObject) != MS_TYPE_LIST) {
          result = msVmErrorAt(L, frame, "invalid import name table");
          break;
        }
        struct MsList* names = (struct MsList*)namesObject;
        for (int64_t i = 0; i < names->len; ++i) {
          struct MsObject* nameObject = names->items[i];
          if (nameObject == NULL || msObjectTag(nameObject) != MS_TYPE_STRING) {
            result = msVmErrorAt(L, frame, "invalid import name");
            break;
          }
          struct MsObject* value = msModulesGetAttr(L, module, (struct MsString*)nameObject);
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          if (!msVmCanPush(co, frame, windowEnd)) {
            result = msVmErrorAt(L, frame, "evaluation stack overflow");
            break;
          }
          co->stack[co->stackTop++] = value;
        }
        break;
      }
      case MS_OP_ADD:
        if (msOpDecodeA(instr) == 1) {
          if (!msVmCanPop(co, frame)) {
            result = msVmErrorAt(L, frame, "evaluation stack underflow");
            break;
          }
          struct MsObject* operand = co->stack[--co->stackTop];
          struct MsObject* value = msVmUnaryOp(L, MS_OP_ADD, operand);
          frame = &co->frames[co->frameCount - 1];
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          co->stack[co->stackTop++] = value;
          break;
        }
        // fallthrough
      case MS_OP_SUB:
      case MS_OP_MUL:
      case MS_OP_DIV:
      case MS_OP_FLOORDIV:
      case MS_OP_MOD:
      case MS_OP_POW:
      case MS_OP_BITAND:
      case MS_OP_BITOR:
      case MS_OP_BITXOR:
      case MS_OP_SHL:
      case MS_OP_SHR: {
        if (co->stackTop < frame->baseIndex + frame->proto->localCount + 2) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* rhs = co->stack[--co->stackTop];
        struct MsObject* lhs = co->stack[--co->stackTop];
        struct MsObject* value = msVmBinaryOp(L, msOpDecodeOp(instr), lhs, rhs);
        frame = &co->frames[co->frameCount - 1];
        if (value == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[co->stackTop++] = value;
        break;
      }
      case MS_OP_NEG:
      case MS_OP_INVERT:
      case MS_OP_NOT: {
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* operand = co->stack[--co->stackTop];
        struct MsObject* value = msVmUnaryOp(L, msOpDecodeOp(instr), operand);
        frame = &co->frames[co->frameCount - 1];
        if (value == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[co->stackTop++] = value;
        break;
      }
      case MS_OP_EQ:
      case MS_OP_NE:
      case MS_OP_LT:
      case MS_OP_LE:
      case MS_OP_GT:
      case MS_OP_GE:
      case MS_OP_IS:
      case MS_OP_IN: {
        bool compared = false;
        result = msVmCompare(L, co, frame, msOpDecodeOp(instr), &compared);
        frame = &co->frames[co->frameCount - 1];
        if (result == MS_OK) {
          co->stack[co->stackTop++] = msNewBool(L, compared);
        }
        break;
      }
      case MS_OP_CMP_CHAIN: {
        MsOpCode op = (MsOpCode)msOpDecodeA(instr);
        if (op < MS_OP_EQ || op > MS_OP_IN) {
          result = msVmErrorAt(L, frame, "invalid comparison chain opcode");
          break;
        }
        if (co->stackTop < frame->baseIndex + frame->proto->localCount + 2) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* right = co->stack[co->stackTop - 1];
        bool compared = false;
        result = msVmCompare(L, co, frame, op, &compared);
        frame = &co->frames[co->frameCount - 1];
        if (result != MS_OK) {
          break;
        }
        co->stack[co->stackTop++] = compared ? right : msNewBool(L, false);
        if (!compared) {
          frame->pc += msOpDecodeBx(instr);
        }
        break;
      }
      case MS_OP_JUMP: {
        int32_t offset = msOpDecodeSAx(instr);
        if (offset < 0) {
          // safepoint: scheduler preemption and GC handshake.
        }
        msVmJumpBy(frame, offset);
        break;
      }
      case MS_OP_JUMP_IF_FALSE:
      case MS_OP_JUMP_IF_TRUE:
      case MS_OP_JUMP_IF_NIL: {
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* condition = co->stack[--co->stackTop];
        bool truthy = false;
        result = msObjectTruthy(L, condition, &truthy);
        frame = &co->frames[co->frameCount - 1];
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        MsOpCode op = msOpDecodeOp(instr);
        bool shouldJump = op == MS_OP_JUMP_IF_NIL
            ? msObjectTag(condition) == MS_TYPE_NIL
            : truthy == (op == MS_OP_JUMP_IF_TRUE);
        if (shouldJump) {
          int32_t offset = msOpDecodeSAx(instr);
          if (offset < 0) {
            // safepoint: scheduler preemption and GC handshake.
          }
          msVmJumpBy(frame, offset);
        }
        break;
      }
      case MS_OP_BUILD_SET:
      case MS_OP_SET_ADD:
        msRaiseRuntimeError(L, "set type not implemented (task 32)");
        result = msVmPropagatedErrorAt(L, frame);
        break;
      case MS_OP_DICT_ADD: {
        int depth = msOpDecodeA(instr);
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        if (depth < 1 || co->stackTop - evaluationBase < depth + 2) {
          result = msVmErrorAt(L, frame, "invalid dict add depth");
          break;
        }
        struct MsObject* target = co->stack[co->stackTop - depth - 2];
        if (msObjectTag(target) != MS_TYPE_DICT) {
          msRaiseTypeError(L, "dict add requires a dict target");
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        struct MsObject* key = co->stack[co->stackTop - 2];
        struct MsObject* value = co->stack[co->stackTop - 1];
        result = msDictSetValue(L, (struct MsDict*)target, key, value);
        frame = &co->frames[co->frameCount - 1];
        if (result == MS_OK) {
          co->stackTop -= 2;
        } else {
          result = msVmPropagatedErrorAt(L, frame);
        }
        break;
      }
      case MS_OP_FORMAT_VALUE:
        result = msVmFormatValue(L, co, co->frameCount - 1);
        frame = &co->frames[co->frameCount - 1];
        break;
      case MS_OP_BUILD_STRING:
        result = msVmBuildString(L, co, co->frameCount - 1, msOpDecodeBx(instr));
        frame = &co->frames[co->frameCount - 1];
        break;
      case MS_OP_BUILD_LIST:
      case MS_OP_BUILD_DICT: {
        bool isDict = msOpDecodeOp(instr) == MS_OP_BUILD_DICT;
        int items = msOpDecodeA(instr);
        int count = isDict ? items * 2 : items;
        int base = co->stackTop - count;
        if (base < frame->baseIndex + frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        if (count == 0 && !msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        struct MsObject* container = isDict ? msNewDict(L) : msNewList(L, items);
        if (container == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        size_t rootDepth = L->gc.rootCount;
        result = msVmRootPush(L, container);
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        for (int i = 0; i < count; i += isDict ? 2 : 1) {
          if (isDict) {
            result = msDictSetValue(L, (struct MsDict*)container, co->stack[base + i], co->stack[base + i + 1]);
          } else {
            result = msListAppendValue(L, (struct MsList*)container, co->stack[base + i]);
          }
          frame = &co->frames[co->frameCount - 1];
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
        }
        msVmRootRestore(L, rootDepth);
        if (result != MS_OK) {
          break;
        }
        co->stackTop = base;
        co->stack[co->stackTop++] = container;
        break;
      }
      case MS_OP_SLICE:
      case MS_OP_SET_SLICE:
      case MS_OP_DEL_SLICE: {
        MsOpCode op = msOpDecodeOp(instr);
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        int required = op == MS_OP_SET_SLICE ? 5 : 4;
        if (co->stackTop - evaluationBase < required) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        int base = co->stackTop - required;
        if (op != MS_OP_SLICE) {
          int targetOffset = op == MS_OP_SET_SLICE ? 1 : 0;
          struct MsObject* target = co->stack[base + targetOffset];
          if (msObjectTag(target) != MS_TYPE_LIST) {
            msRaiseTypeError(L, "not subscriptable with slice");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          struct MsList* list = (struct MsList*)target;
          int componentBase = base + targetOffset + 1;
          struct MsSliceRange range;
          bool unpacked = msSliceUnpack(L, list->len, co->stack[componentBase],
              co->stack[componentBase + 1], co->stack[componentBase + 2], &range);
          frame = &co->frames[co->frameCount - 1];
          if (!unpacked) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          result = op == MS_OP_SET_SLICE
              ? msListSetSlice(L, list, &range, co->stack[base])
              : msListDelSlice(L, list, &range);
          frame = &co->frames[co->frameCount - 1];
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          co->stackTop = base;
          break;
        }
        struct MsObject* target = co->stack[base];
        MsObjTag tag = msObjectTag(target);
        int64_t length = 0;
        if (tag == MS_TYPE_LIST) {
          length = msListLen((struct MsList*)target);
        } else if (tag == MS_TYPE_STRING) {
          struct MsString* string = (struct MsString*)target;
          length = (int64_t)msUtf8RuneCount(msStringData(string), msStringByteLen(string));
        } else {
          msRaiseTypeError(L, "not subscriptable with slice");
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        struct MsSliceRange range;
        bool unpacked = msSliceUnpack(L, length, co->stack[base + 1], co->stack[base + 2],
            co->stack[base + 3], &range);
        frame = &co->frames[co->frameCount - 1];
        if (!unpacked) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        struct MsObject* value = tag == MS_TYPE_LIST
            ? msListSlice(L, (struct MsList*)target, &range)
            : msStrSlice(L, (struct MsString*)target, &range);
        frame = &co->frames[co->frameCount - 1];
        if (value == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stackTop = base;
        co->stack[co->stackTop++] = value;
        break;
      }
      case MS_OP_INDEX:
      case MS_OP_SET_INDEX:
      case MS_OP_DEL_INDEX:
      case MS_OP_APPEND: {
        MsOpCode op = msOpDecodeOp(instr);
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        int appendDepth = msOpDecodeA(instr);
        if (op == MS_OP_APPEND
            && (appendDepth < 1 || co->stackTop - evaluationBase < appendDepth + 1)) {
          result = msVmErrorAt(L, frame, "invalid append depth");
          break;
        }
        int required = op == MS_OP_APPEND ? appendDepth + 1 : op == MS_OP_SET_INDEX ? 3 : 2;
        if (co->stackTop - evaluationBase < required) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* target = co->stack[co->stackTop - required];
        if (op != MS_OP_APPEND && msObjectTag(target) == MS_TYPE_INSTANCE) {
          MsMagicId id = op == MS_OP_INDEX ? MS_MAGIC_GETITEM
              : op == MS_OP_SET_INDEX ? MS_MAGIC_SETITEM : MS_MAGIC_DELITEM;
          struct MsObject* arguments[2];
          arguments[0] = co->stack[co->stackTop - required + 1];
          int argc = 1;
          if (op == MS_OP_SET_INDEX) {
            arguments[1] = co->stack[co->stackTop - 1];
            argc = 2;
          }
          struct MsObject* value = NULL;
          result = msMagicCall(L, target, id, argc, arguments, &value);
          frame = &co->frames[co->frameCount - 1];
          if (result == MS_OK && value == NULL) {
            msRaiseTypeError(L, "object is not subscriptable");
            result = msStateErrorResult(L);
          }
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          if (op == MS_OP_INDEX) {
            co->stack[co->stackTop - 2] = value;
            --co->stackTop;
          } else {
            co->stackTop -= required;
          }
          break;
        }
        if (op != MS_OP_APPEND && msObjectTag(target) == MS_TYPE_DICT) {
          struct MsDict* dict = (struct MsDict*)target;
          struct MsObject* key = co->stack[co->stackTop - required + 1];
          if (op == MS_OP_INDEX) {
            struct MsObject* value = msDictGetValue(L, dict, key);
            frame = &co->frames[co->frameCount - 1];
            if (value == NULL) {
              if (msStateErrorResult(L) == MS_OK) {
                msRaiseRuntimeError(L, "KeyError");
              }
              result = msVmPropagatedErrorAt(L, frame);
              break;
            }
            co->stack[co->stackTop - 2] = value;
            --co->stackTop;
          } else if (op == MS_OP_SET_INDEX) {
            result = msDictSetValue(L, dict, key, co->stack[co->stackTop - 1]);
            frame = &co->frames[co->frameCount - 1];
            if (result == MS_OK) {
              co->stackTop -= 3;
            }
          } else {
            result = msDictDeleteKey(L, dict, key);
            frame = &co->frames[co->frameCount - 1];
            if (result == MS_OK) {
              co->stackTop -= 2;
            }
          }
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
          }
          break;
        }
        if (msObjectTag(target) == MS_TYPE_RANGE) {
          if (op != MS_OP_INDEX) {
            msRaiseTypeError(L, "range object does not support item assignment or deletion");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          struct MsObject* indexObject = co->stack[co->stackTop - 1];
          if (msObjectTag(indexObject) != MS_TYPE_INT) {
            msRaiseTypeError(L, "range indices must be int");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          int64_t index = 0;
          if (!msIntToInt64Checked(indexObject, &index)) {
            msRaiseRuntimeError(L, "OverflowError: range index does not fit int64");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          struct MsObject* value = msRangeGet(L, (const struct MsRange*)target, index);
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          co->stack[co->stackTop - 2] = value;
          --co->stackTop;
          break;
        }
        if (op == MS_OP_INDEX && msObjectTag(target) == MS_TYPE_STRING) {
          struct MsObject* indexObject = co->stack[co->stackTop - 1];
          if (msObjectTag(indexObject) != MS_TYPE_INT) {
            msRaiseTypeError(L, "string indices must be int");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          int64_t index = 0;
          if (!msIntToInt64Checked(indexObject, &index)) {
            msRaiseRuntimeError(L, "OverflowError: string index does not fit int64");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          struct MsObject* value = msVmStringGet(L, (struct MsString*)target, index);
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          co->stack[co->stackTop - 2] = value;
          --co->stackTop;
          break;
        }
        if (msObjectTag(target) != MS_TYPE_LIST) {
          msRaiseTypeError(L, "list operation requires a list target");
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        struct MsList* list = (struct MsList*)target;
        if (op == MS_OP_APPEND) {
          result = msListAppendValue(L, list, co->stack[co->stackTop - 1]);
          if (result == MS_OK) {
            --co->stackTop;
          } else {
            result = msVmPropagatedErrorAt(L, frame);
          }
          break;
        }
        struct MsObject* indexObject = co->stack[co->stackTop - required + 1];
        if (msObjectTag(indexObject) != MS_TYPE_INT) {
          msRaiseTypeError(L, "list indices must be int");
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        int64_t index = 0;
        if (!msIntToInt64Checked(indexObject, &index)) {
          msRaiseRuntimeError(L, "OverflowError: list index does not fit int64");
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        if (op == MS_OP_INDEX) {
          struct MsObject* value = msListGetValue(L, list, index);
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          co->stack[co->stackTop - 2] = value;
          --co->stackTop;
          break;
        }
        if (op == MS_OP_SET_INDEX) {
          result = msListSetValue(L, list, index, co->stack[co->stackTop - 1]);
          if (result == MS_OK) {
            co->stackTop -= 3;
          }
        } else {
          result = msListDelete(L, list, index);
          if (result == MS_OK) {
            co->stackTop -= 2;
          }
        }
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
        }
        break;
      }
      case MS_OP_GET_ITER: {
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        int sourceIndex = co->stackTop - 1;
        struct MsObject* iterator = NULL;
        result = msIterGetIter(L, co->stack[sourceIndex], &iterator);
        frame = &co->frames[co->frameCount - 1];
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[sourceIndex] = iterator;
        break;
      }
      case MS_OP_ITER_NEXT: {
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* value = NULL;
        bool hasValue = false;
        result = msIterNext(L, co->stack[co->stackTop - 1], &value, &hasValue);
        frame = &co->frames[co->frameCount - 1];
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        if (hasValue) {
          if (!msVmCanPush(co, frame, windowEnd)) {
            result = msVmErrorAt(L, frame, "evaluation stack overflow");
            break;
          }
          co->stack[co->stackTop++] = value;
        } else {
          --co->stackTop;
          msVmJumpBy(frame, msOpDecodeSAx(instr));
        }
        break;
      }
      case MS_OP_POP: {
        int count = msOpDecodeA(instr);
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        if (co->stackTop - evaluationBase < count) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        co->stackTop -= count;
        break;
      }
      case MS_OP_UNPACK: {
        result = msVmUnpack(L, co, frame, msOpDecodeA(instr), msOpDecodeBx(instr), windowEnd);
        frame = &co->frames[co->frameCount - 1];
        break;
      }
      case MS_OP_LOAD_METHOD: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING || !msVmCanPop(co, frame)
            || !msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "invalid method load");
          break;
        }
        struct MsObject* receiver = NULL;
        struct MsObject* callable = msObjLoadMethod(L, co->stack[co->stackTop - 1],
            (struct MsString*)nameObject, &receiver);
        if (callable == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[co->stackTop - 1] = receiver;
        co->stack[co->stackTop++] = callable;
        break;
      }
      case MS_OP_LOAD_SUPER: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING || !msVmCanPop(co, frame)
            || !msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "invalid super load");
          break;
        }
        struct MsFunction* function = frame->function;
        struct MsType* base = function == NULL || function->homeClass == NULL
            ? NULL : function->homeClass->type.base;
        struct MsObject* callable = NULL;
        if (base != NULL && (base->flags & MS_TYPE_FLAG_SCRIPT_CLASS) != 0) {
          callable = msClassFindMethod((struct MsClass*)base, (struct MsString*)nameObject);
        }
        if (callable == NULL) {
          msRaiseRuntimeError(L, "AttributeError: super method '%s' is not defined",
              msStringData((struct MsString*)nameObject));
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[co->stackTop++] = callable;
        break;
      }
      case MS_OP_GET_ATTR:
      case MS_OP_SET_ATTR:
      case MS_OP_DEL_ATTR: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING) {
          result = msVmErrorAt(L, frame, "invalid attribute name");
          break;
        }
        MsOpCode op = msOpDecodeOp(instr);
        int required = op == MS_OP_SET_ATTR ? 2 : 1;
        if (co->stackTop < frame->baseIndex + frame->proto->localCount + required) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsString* name = (struct MsString*)nameObject;
        if (op == MS_OP_GET_ATTR) {
          struct MsObject* value = msObjGetAttr(L, co->stack[co->stackTop - 1], name);
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
          } else {
            co->stack[co->stackTop - 1] = value;
          }
        } else if (op == MS_OP_SET_ATTR) {
          struct MsObject* obj = co->stack[co->stackTop - 2];
          struct MsObject* value = co->stack[co->stackTop - 1];
          result = msObjSetAttr(L, obj, name, value);
          if (result == MS_OK) {
            co->stackTop -= 2;
          }
        } else {
          struct MsObject* obj = co->stack[co->stackTop - 1];
          result = msObjDelAttr(L, obj, name);
          if (result == MS_OK) {
            --co->stackTop;
          }
        }
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
        }
        break;
      }
      case MS_OP_MAKE_CLASS: {
        struct MsObject* nameObject = msVmConstAt(L, frame, msOpDecodeBx(instr), &result);
        if (nameObject == NULL) {
          break;
        }
        if (msObjectTag(nameObject) != MS_TYPE_STRING) {
          result = msVmErrorAt(L, frame, "invalid class name");
          break;
        }
        int methodCount = msOpDecodeA(instr);
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        if (!msVmCanPop(co, frame) || msObjectTag(co->stack[co->stackTop - 1]) != MS_TYPE_INT) {
          result = msVmErrorAt(L, frame, "invalid class static count");
          break;
        }
        int64_t staticCount = 0;
        if (!msIntToInt64Checked(co->stack[co->stackTop - 1], &staticCount)) {
          result = msVmErrorAt(L, frame, "invalid class stack");
          break;
        }
        int64_t availableSlots = co->stackTop - evaluationBase;
        if (availableSlots < 2) {
          result = msVmErrorAt(L, frame, "invalid class stack");
          break;
        }
        int64_t availablePairs = (availableSlots - 2) / 2;
        if (staticCount < 0 || staticCount > availablePairs
            || (int64_t)methodCount > availablePairs - staticCount) {
          result = msVmErrorAt(L, frame, "invalid class stack");
          break;
        }
        int64_t pairCount = (int64_t)methodCount + staticCount;
        int base = co->stackTop - (int)(2 * pairCount + 2);
        result = msVmEnsureStack(L, co, co->stackTop + 1);
        if (result != MS_OK) {
          break;
        }
        struct MsObject* klass = msNewClass(L, (struct MsString*)nameObject);
        if (klass == NULL) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stack[co->stackTop++] = klass;
        struct MsObject* baseObject = co->stack[base];
        if (msObjectTag(baseObject) != MS_TYPE_NIL) {
          if (msObjectTag(baseObject) != MS_TYPE_CLASS) {
            msRaiseTypeError(L, "base must be a class");
            result = msStateErrorResult(L);
          } else if (!msClassIsUserDefined(L, baseObject)) {
            msRaiseTypeError(L, "built-in non-exception types cannot be base classes");
            result = msStateErrorResult(L);
          } else {
            result = msClassSetBase(L, (struct MsClass*)klass, &((struct MsClass*)baseObject)->type);
          }
        }
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        int staticBase = base + 1 + 2 * methodCount;
        for (int64_t i = 0; i < pairCount && result == MS_OK; ++i) {
          int offset = (int)(2 * i);
          struct MsString* methodName = NULL;
          struct MsObject* function = NULL;
          if (i < methodCount) {
            methodName = (struct MsString*)co->stack[base + 1 + offset];
            function = co->stack[base + 1 + offset + 1];
          } else {
            methodName = (struct MsString*)co->stack[staticBase + offset - 2 * methodCount];
            function = co->stack[staticBase + offset - 2 * methodCount + 1];
          }
          if (methodName == NULL || msObjectTag((struct MsObject*)methodName) != MS_TYPE_STRING
              || function == NULL) {
            result = msVmErrorAt(L, frame, "invalid class method entry");
            break;
          }
          if (i < methodCount) {
            result = msClassAddMethod(L, (struct MsClass*)klass, methodName, function);
          } else {
            result = msClassAddStatic(L, (struct MsClass*)klass, methodName, function);
          }
        }
        if (result != MS_OK) {
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        if (msClassFindMethod((struct MsClass*)klass, L->magicNames[MS_MAGIC_EQ]) != NULL
            && msClassFindMethod((struct MsClass*)klass, L->magicNames[MS_MAGIC_HASH]) == NULL) {
          fprintf(stderr, "warning: class '%s' defines __eq__ without __hash__; using identity hash\n",
              msStringData((struct MsString*)nameObject));
        }
        co->stackTop = base;
        co->stack[co->stackTop++] = klass;
        break;
      }
      case MS_OP_MAKE_FUNCTION:
      case MS_OP_MAKE_LAMBDA: {
        const struct MsProto* proto = msProtoConstProto(frame->proto, msOpDecodeBx(instr));
        if (proto == NULL) {
          result = msVmErrorAt(L, frame, "invalid function constant");
          break;
        }
        int defaultCount = proto->defaultCount;
        int evaluationBase = frame->baseIndex + frame->proto->localCount;
        if (defaultCount < 0 || defaultCount > proto->paramCount) {
          result = msVmErrorAt(L, frame, "invalid function default count");
          break;
        }
        if (co->stackTop < evaluationBase || co->stackTop - evaluationBase < defaultCount) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        int defaultsBase = co->stackTop - defaultCount;
        if (defaultsBase >= windowEnd) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        struct MsObject** defaults = NULL;
        if (defaultCount > 0) {
          if ((size_t)defaultCount > SIZE_MAX / sizeof(*defaults)) {
            result = msVmOom(L);
            break;
          }
          defaults = msAlloc((size_t)defaultCount * sizeof(*defaults));
          if (defaults == NULL) {
            result = msVmOom(L);
            break;
          }
          memcpy(defaults, co->stack + defaultsBase, (size_t)defaultCount * sizeof(*defaults));
        }
        struct MsObject* function = msNewFunction(L, (struct MsProto*)proto);
        if (function != NULL) {
          ((struct MsFunction*)function)->module = frame->module;
        }
        if (function == NULL) {
          msFree(defaults);
          result = msVmPropagatedErrorAt(L, frame);
          break;
        }
        co->stackTop = defaultsBase;
        co->stack[co->stackTop++] = function;
        msFunctionAttachDefaults((struct MsFunction*)function, defaults, defaultCount);
        struct MsUpvalue** upvalues = msVmAssembleUpvalues(L, co, frame, proto, &result);
        if (result != MS_OK) {
          break;
        }
        msFunctionAttachUpvalues((struct MsFunction*)function, upvalues, proto->upvalueCount);
        break;
      }
      case MS_OP_CALL:
      case MS_OP_CALL_KW:
      case MS_OP_CALL_METHOD:
      case MS_OP_TAIL_CALL: {
        // safepoint: scheduler preemption and GC handshake.
        bool tail = msOpDecodeOp(instr) == MS_OP_TAIL_CALL;
        bool methodCall = msOpDecodeOp(instr) == MS_OP_CALL_METHOD;
        struct MsCallArgs args;
        int base = 0;
        if (methodCall) {
          int argc = msOpDecodeA(instr);
          int evaluationBase = frame->baseIndex + frame->proto->localCount;
          base = co->stackTop - argc;
          if (base - 2 < evaluationBase) {
            result = msVmErrorAt(L, frame, "invalid method call stack");
            break;
          }
          struct MsObject* receiver = co->stack[base - 2];
          struct MsObject* method = co->stack[base - 1];
          co->stack[base - 2] = method;
          bool bind = msObjectTag(receiver) != MS_TYPE_NIL;
          if (bind) {
            co->stack[base - 1] = receiver;
            ++argc;
          } else {
            memmove(co->stack + base - 1, co->stack + base, (size_t)argc * sizeof(*co->stack));
            --co->stackTop;
          }
          --base;
          args = (struct MsCallArgs){.pos = co->stack + base, .posLen = argc};
        } else {
          result = msVmDecodeCallArgs(L, co, frame, instr, &args, &base);
          if (result != MS_OK) {
            break;
          }
        }
        struct MsObject* callable = co->stack[base - 1];
        if (msObjectTag(callable) == MS_TYPE_FUNCTION) {
          struct MsFunction* function = (struct MsFunction*)callable;
          struct MsProto* proto = function->proto;
          if (proto != NULL && proto->isAsync) {
            msRaiseRuntimeError(L, "RuntimeError: async call requires the scheduler (v0.3)");
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          if (tail) {
            result = msVmTailCallFunctionAt(L, co, function, &args);
          } else {
            result = msVmPushFrameAt(L, co, function, &args, true, base);
          }
          if (result == MS_OK) {
            frame = &co->frames[co->frameCount - 1];
          }
          break;
        }
        if (msObjectTag(callable) == MS_TYPE_BOUND_METHOD && tail
            && msObjectTag(((struct MsBoundMethod*)callable)->callable) == MS_TYPE_FUNCTION) {
          result = msVmTailCallBoundFunction(L, co, (struct MsBoundMethod*)callable, &args);
          if (result == MS_OK) {
            frame = &co->frames[co->frameCount - 1];
          } else {
            result = msVmPropagatedErrorAt(L, frame);
          }
          break;
        }
        if (msObjectTag(callable) == MS_TYPE_BOUND_METHOD || msObjectTag(callable) == MS_TYPE_INSTANCE) {
          struct MsObject* value = NULL;
          result = msObjectTag(callable) == MS_TYPE_BOUND_METHOD
              ? msVmCallBoundMethod(L, co, (struct MsBoundMethod*)callable, &args, &value)
              : msVmCallObject(L, co, callable, &args, &value);
          if (result != MS_OK || value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          frame = &co->frames[co->frameCount - 1];
          if (tail) {
            if (msVmReturnValue(co, frame, value, stopAt)) {
              return MS_OK;
            }
          } else {
            co->stackTop = base - 1;
            co->stack[co->stackTop++] = value;
          }
          break;
        }
        struct MsCType* cType = msCTypeFromObject(L, callable);
        if (cType != NULL) {
          struct MsObject* instance = NULL;
          result = msVmInstantiateCType(L, cType, &args, &instance);
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          frame = &co->frames[co->frameCount - 1];
          if (tail) {
            if (msVmReturnValue(co, frame, instance, stopAt)) {
              return MS_OK;
            }
          } else {
            co->stackTop = base - 1;
            co->stack[co->stackTop++] = instance;
          }
          break;
        }
        if (msObjectTag(callable) == MS_TYPE_CLASS && msClassIsUserDefined(L, callable)) {
          struct MsObject* instance = NULL;
          result = msVmInstantiateClass(L, co, (struct MsClass*)callable, &args, base, &instance);
          if (result != MS_OK) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          frame = &co->frames[co->frameCount - 1];
          if (tail) {
            if (msVmReturnValue(co, frame, instance, stopAt)) {
              return MS_OK;
            }
          } else {
            co->stackTop = base - 1;
            co->stack[co->stackTop++] = instance;
          }
          break;
        }
        if (msObjectTag(callable) == MS_TYPE_C_FUNCTION) {
          MsCFunction function = msAsCFunction(callable);
          struct MsObject* value = NULL;
          result = msVmInvokeCFunction(L, function, &args, &value);
          if (result != MS_OK) {
            break;
          }
          frame = &co->frames[co->frameCount - 1];
          if (value == NULL) {
            result = msVmPropagatedErrorAt(L, frame);
            break;
          }
          if (tail) {
            if (msVmReturnValue(co, frame, value, stopAt)) {
              return MS_OK;
            }
          } else {
            co->stackTop = base - 1;
            co->stack[co->stackTop++] = value;
          }
          break;
        }
        const struct MsString* typeName = msHeapType(&L->heap, msObjectTag(callable))->name;
        msRaiseTypeError(L, "'%s' object is not callable", msStringData(typeName));
        result = msVmPropagatedErrorAt(L, frame);
        break;
      }
      case MS_OP_EXC_INFO: {
        int excSlot = msOpDecodeA(instr);
        if (excSlot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "exception info local index out of bounds");
          break;
        }
        if (co->stackTop < frame->baseIndex + frame->proto->localCount
            || (int64_t)co->stackTop + 3 > windowEnd) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        struct MsObject* value = co->stack[frame->baseIndex + excSlot];
        struct MsException* exception = msExceptionFromObject(L, value);
        MS_ASSERT(exception != NULL);
        if (exception == NULL) {
          result = msVmErrorAt(L, frame, "exception info requires an exception");
          break;
        }
        result = msExceptionCaptureTraceback(L, co, exception);
        if (result != MS_OK) {
          msStateSetOom(L);
          break;
        }
        frame = &co->frames[co->frameCount - 1];
        co->stack[co->stackTop++] = (struct MsObject*)exception->instance.klass;
        co->stack[co->stackTop++] = value;
        co->stack[co->stackTop++] = exception->traceback;
        break;
      }
      case MS_OP_EXCEPTION_MATCH: {
        int excSlot = msOpDecodeA(instr);
        int typeSlot = msOpDecodeBx(instr);
        if (excSlot >= frame->proto->localCount || typeSlot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "exception match local index out of bounds");
          break;
        }
        if (!msVmCanPush(co, frame, windowEnd)) {
          result = msVmErrorAt(L, frame, "evaluation stack overflow");
          break;
        }
        struct MsObject* exception = co->stack[frame->baseIndex + excSlot];
        struct MsObject* type = co->stack[frame->baseIndex + typeSlot];
        if (msObjectTag(type) != MS_TYPE_CLASS
            || !msExceptionIsExceptionClass(L, (const struct MsClass*)type)) {
          result = msVmErrorAt(L, frame, "except requires an exception class");
          break;
        }
        bool matched = msExceptionIsA(L, exception, (struct MsClass*)type);
        co->stack[co->stackTop++] = msHeapBool(&L->heap, matched);
        break;
      }
      case MS_OP_RAISE:
      case MS_OP_RERAISE: {
        int slot = msOpDecodeA(instr);
        if (slot >= frame->proto->localCount) {
          result = msVmErrorAt(L, frame, "exception local index out of bounds");
          break;
        }
        struct MsObject* exception = co->stack[frame->baseIndex + slot];
        if (msOpDecodeOp(instr) == MS_OP_RERAISE) {
          result = msVmRaiseAt(L, co, stopAt, exception, true);
        } else if (msOpDecodeBx(instr) == 0) {
          result = msVmRaiseAt(L, co, stopAt, exception, false);
        } else {
          int causeSlot = msOpDecodeBx(instr) - 1;
          if (causeSlot >= frame->proto->localCount) {
            result = msVmErrorAt(L, frame, "exception cause local index out of bounds");
            break;
          }
          struct MsObject* cause = co->stack[frame->baseIndex + causeSlot];
          result = msVmRaiseFromAt(L, co, stopAt, exception, cause);
        }
        break;
      }
      case MS_OP_PRINT_EXPR: {
        int frameIndex = co->frameCount - 1;
        result = msVmPrintExpr(L, co, frameIndex);
        frame = &co->frames[frameIndex];
        break;
      }
      case MS_OP_RETURN: {
        if (!msVmCanPop(co, frame)) {
          result = msVmErrorAt(L, frame, "evaluation stack underflow");
          break;
        }
        struct MsObject* returnValue = co->stack[--co->stackTop];
        if (msVmReturnValue(co, frame, returnValue, stopAt)) {
          return MS_OK;
        }
        break;
      }
      default:
        MS_ASSERT(!"opcode not implemented");
        result = msVmErrorAt(L, frame, "opcode not implemented");
        break;
    }
    if (result != MS_OK) {
      if (result == MS_ERROR_RUNTIME) {
        if (msExceptionFromObject(L, L->error) != NULL) {
          MsOpCode errorOp = msOpDecodeOp(instr);
          if (errorOp != MS_OP_RAISE && errorOp != MS_OP_RERAISE) {
            result = msVmRaiseAt(L, co, stopAt, L->error, false);
            if (result == MS_OK) {
              continue;
            }
          }
        } else if (L->error != NULL && msObjectTag(L->error) != MS_TYPE_STRING) {
          result = msVmRaiseAt(L, co, stopAt, L->error, false);
          if (result == MS_OK) {
            continue;
          }
        } else {
          result = msVmRaiseLegacyAt(L, co, stopAt);
          if (result == MS_OK) {
            continue;
          }
        }
      }
      msVmDiscardFrames(co, stopAt);
      co->stackTop = entryTop;
      return result;
    }
  }
  return MS_OK;
}

MsResult msCallProto(MsState* L, struct MsCoroutine* co, struct MsProto* proto,
    int argc, struct MsObject** argv, struct MsObject** out) {
  if (out == NULL) {
    return msVmRuntimeError(L, "null return slot");
  }
  *out = NULL;
  int entryFrames = co->frameCount;
  int entryTop = co->stackTop;
  MsResult result = msVmPushFrame(L, co, proto, argc, argv);
  if (result != MS_OK) {
    co->frameCount = entryFrames;
    co->stackTop = entryTop;
    return result;
  }

  result = msVmRun(L, co, entryFrames);
  if (result != MS_OK) {
    co->frameCount = entryFrames;
    co->stackTop = entryTop;
    return result;
  }
  MS_ASSERT(co->stackTop == entryTop + 1);
  *out = co->stack[entryTop];
  return MS_OK;
}

MsResult msCallProtoInModule(MsState* L, struct MsCoroutine* co, struct MsModule* module,
    struct MsProto* proto, int argc, struct MsObject** argv, struct MsObject** out) {
  if (out == NULL || module == NULL) {
    return msVmRuntimeError(L, "invalid module call arguments");
  }
  *out = NULL;
  int entryFrames = co->frameCount;
  int entryTop = co->stackTop;
  MsResult result = msVmPushFrame(L, co, proto, argc, argv);
  if (result == MS_OK) {
    co->frames[co->frameCount - 1].module = module;
    result = msVmRun(L, co, entryFrames);
  }
  if (result != MS_OK) {
    co->frameCount = entryFrames;
    co->stackTop = entryTop;
    return result;
  }
  MS_ASSERT(co->stackTop == entryTop + 1);
  *out = co->stack[entryTop];
  return MS_OK;
}
