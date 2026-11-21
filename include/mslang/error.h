#ifndef MSLANG_INCLUDE_MSLANG_ERROR_H_
#define MSLANG_INCLUDE_MSLANG_ERROR_H_

#include <stdbool.h>

#include <mslang/state.h>

// Returns whether L has a pending runtime, syntax, or allocation error. NULL L returns false.
MS_API bool msErrorOccurred(MsState* L);

// Takes and clears L's current error object. Root the returned object before subsequent allocation.
MS_API MsObject* msErrorGet(MsState* L);

// Clears L's current error. L may be NULL.
MS_API void msErrorClear(MsState* L);

// Sets excObj as L's pending runtime error. L and excObj must be non-NULL.
MS_API void msRaise(MsState* L, MsObject* excObj);

// Raises a formatted TypeError. Formatting or allocation failure is reported as OOM where applicable.
MS_API void msRaiseTypeError(MsState* L, const char* fmt, ...);

// Raises a formatted ValueError. Formatting or allocation failure is reported as OOM where applicable.
MS_API void msRaiseValueError(MsState* L, const char* fmt, ...);

// Raises a formatted RuntimeError. Formatting or allocation failure is reported as OOM where applicable.
MS_API void msRaiseRuntimeError(MsState* L, const char* fmt, ...);

// Raises a formatted OSError and appends the system message for sysErrno.
MS_API void msRaiseOSError(MsState* L, int sysErrno, const char* fmt, ...);

#endif  // MSLANG_INCLUDE_MSLANG_ERROR_H_
