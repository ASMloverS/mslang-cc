#include "vm/ms_state_internal.h"

#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "core/ms_memory.h"

void msStateSetOom(MsState* L) {
  L->error = NULL;
  L->errorResult = MS_ERROR_OOM;
}

void msStateSetError(MsState* L, MsResult result, const char* message, size_t messageLen) {
  struct MsString* error = msStringNew(&L->heap, message, messageLen);
  if (error == NULL) {
    msStateSetOom(L);
    return;
  }
  L->error = (struct MsObject*)error;
  L->errorResult = result;
}

bool msStateAddSize(size_t left, size_t right, size_t* out) {
  if (left > SIZE_MAX - right) {
    return false;
  }
  *out = left + right;
  return true;
}

void msStateRaiseV(MsState* L, const char* prefix, const char* suffix, const char* fmt, va_list args) {
  va_list measureArgs;
  va_copy(measureArgs, args);
  int bodyLen = vsnprintf(NULL, 0, fmt, measureArgs);
  va_end(measureArgs);
  if (bodyLen < 0) {
    msStateSetOom(L);
    return;
  }

  size_t bodySize = (size_t)bodyLen;
  size_t bodyCapacity;
  if (!msStateAddSize(bodySize, 1, &bodyCapacity)) {
    msStateSetOom(L);
    return;
  }
  char* body = msAlloc(bodyCapacity);
  if (body == NULL) {
    msStateSetOom(L);
    return;
  }
  va_list formatArgs;
  va_copy(formatArgs, args);
  int written = vsnprintf(body, bodyCapacity, fmt, formatArgs);
  va_end(formatArgs);
  if (written != bodyLen) {
    msFree(body);
    msStateSetOom(L);
    return;
  }

  size_t prefixLen = strlen(prefix);
  size_t suffixLen = suffix == NULL ? 0 : strlen(suffix);
  size_t separatorLen = suffix == NULL ? 0 : 2;
  size_t bodyEnd;
  size_t separatorEnd;
  size_t messageLen;
  size_t messageCapacity;
  if (!msStateAddSize(prefixLen, bodySize, &bodyEnd)
      || !msStateAddSize(bodyEnd, separatorLen, &separatorEnd)
      || !msStateAddSize(separatorEnd, suffixLen, &messageLen)
      || !msStateAddSize(messageLen, 1, &messageCapacity)) {
    msFree(body);
    msStateSetOom(L);
    return;
  }
  char* message = msAlloc(messageCapacity);
  if (message == NULL) {
    msFree(body);
    msStateSetOom(L);
    return;
  }
  memcpy(message, prefix, prefixLen);
  memcpy(message + prefixLen, body, bodySize);
  if (suffix != NULL) {
    memcpy(message + bodyEnd, ": ", separatorLen);
    memcpy(message + separatorEnd, suffix, suffixLen);
  }
  message[messageLen] = '\0';
  msStateSetError(L, MS_ERROR_RUNTIME, message, messageLen);
  msFree(message);
  msFree(body);
}

struct MsObject* msStateGetGlobal(MsState* L, const struct MsString* name) {
  for (int i = 0; i < L->globalsLen; ++i) {
    if (msStringEquals(L->globals[i].name, name)) {
      return L->globals[i].value;
    }
  }
  return NULL;
}

MsResult msStateSetGlobal(MsState* L, const struct MsString* name, struct MsObject* value) {
  for (int i = 0; i < L->globalsLen; ++i) {
    if (msStringEquals(L->globals[i].name, name)) {
      L->globals[i].value = value;
      return MS_OK;
    }
  }

  if (L->globalsLen == L->globalsCap) {
    int newCap = 8;
    if (L->globalsCap != 0) {
      if (L->globalsCap > INT_MAX / 2) {
        msStateSetOom(L);
        return MS_ERROR_OOM;
      }
      newCap = L->globalsCap * 2;
    }
    if ((size_t)newCap > SIZE_MAX / sizeof(*L->globals)) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    struct MsGlobalEntry* entries = msRealloc(L->globals, (size_t)newCap * sizeof(*entries));
    if (entries == NULL) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    L->globals = entries;
    L->globalsCap = newCap;
  }
  L->globals[L->globalsLen].name = (struct MsString*)name;
  L->globals[L->globalsLen].value = value;
  ++L->globalsLen;
  return MS_OK;
}

const char* msStateErrorMessage(const MsState* L) {
  if (L->error == NULL) {
    return NULL;
  }
  if (msObjectTag(L->error) == MS_TYPE_STRING) {
    return msStringData((const struct MsString*)L->error);
  }
  struct MsException* exception = msExceptionFromObject((MsState*)L, L->error);
  if (exception == NULL) {
    return NULL;
  }
  if (msObjectTag(exception->legacyMessage) == MS_TYPE_STRING) {
    return msStringData((const struct MsString*)exception->legacyMessage);
  }
  struct MsObject* text = msExceptionStr((MsState*)L, exception);
  return text == NULL ? NULL : msStringData((const struct MsString*)text);
}

MsResult msStateErrorResult(const MsState* L) {
  return L->errorResult;
}

void msStateClearError(MsState* L) {
  L->error = NULL;
  L->errorResult = MS_OK;
}

void msRaiseAssertionError(MsState* L, const char* fmt, ...) {
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "AssertionError: ", NULL, fmt, args);
  va_end(args);
}
