#ifndef MSLANG_INCLUDE_MSLANG_CALL_H_
#define MSLANG_INCLUDE_MSLANG_CALL_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

// Calls callable with argc positional arguments, rooting argv for the call. Root other live objects and the result.
MS_API MsObject* msCallObject(MsState* L, MsObject* callable, int64_t argc, MsObject** argv);

// Looks up method on obj and calls it with obj as self. Missing attributes and invalid calls return NULL through L.
MS_API MsObject* msCallMethod(MsState* L, MsObject* obj, const char* method, int64_t argc, MsObject** argv);

// Returns an attribute owned by L. Root the result before subsequent allocation; failures return NULL through L.
MS_API MsObject* msGetAttr(MsState* L, MsObject* obj, const char* name);

// Creates or replaces an instance attribute. Invalid input or allocation failure sets L's error.
MS_API void msSetAttr(MsState* L, MsObject* obj, const char* name, MsObject* v);

// Returns whether obj has name without allocating a bound method. Unsupported objects return false without an error.
MS_API bool msHasAttr(MsState* L, MsObject* obj, const char* name);

// Deletes an instance attribute. Missing attributes and class-object deletion report errors through L.
MS_API void msDelAttr(MsState* L, MsObject* obj, const char* name);

#endif  // MSLANG_INCLUDE_MSLANG_CALL_H_
