#include <mslang/error.h>

#include <stdarg.h>
#include <string.h>

#include "vm/ms_state_internal.h"

bool msErrorOccurred(MsState* L) {
  return L != NULL && L->errorResult != MS_OK;
}

MsObject* msErrorGet(MsState* L) {
  if (L == NULL) {
    return NULL;
  }
  MsObject* error = L->error;
  msStateClearError(L);
  return error;
}

void msErrorClear(MsState* L) {
  if (L != NULL) {
    msStateClearError(L);
  }
}

void msRaise(MsState* L, MsObject* excObj) {
  if (L == NULL || excObj == NULL) {
    return;
  }
  L->error = excObj;
  L->errorResult = MS_ERROR_RUNTIME;
}

void msRaiseTypeError(MsState* L, const char* fmt, ...) {
  if (L == NULL || fmt == NULL) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "TypeError: ", NULL, fmt, args);
  va_end(args);
}

void msRaiseValueError(MsState* L, const char* fmt, ...) {
  if (L == NULL || fmt == NULL) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "ValueError: ", NULL, fmt, args);
  va_end(args);
}

void msRaiseRuntimeError(MsState* L, const char* fmt, ...) {
  if (L == NULL || fmt == NULL) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "", NULL, fmt, args);
  va_end(args);
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable: 4996)
#endif

void msRaiseOSError(MsState* L, int sysErrno, const char* fmt, ...) {
  if (L == NULL || fmt == NULL) {
    return;
  }
  va_list args;
  va_start(args, fmt);
  msStateRaiseV(L, "OSError: ", strerror(sysErrno), fmt, args);
  va_end(args);
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif
