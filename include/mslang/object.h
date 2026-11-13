#ifndef MSLANG_INCLUDE_MSLANG_OBJECT_H_
#define MSLANG_INCLUDE_MSLANG_OBJECT_H_

#include <stdbool.h>

#include <mslang/state.h>

typedef struct MsObject MsObject;

// Returns obj's internal NUL-terminated buffer when obj is a string. The buffer remains owned by L and must
// not be freed. Invalid input returns NULL and sets a runtime error when L is non-NULL.
const char* msAsCString(MsState* L, MsObject* obj);

// Gets obj's attribute. The returned value is owned by L; missing attributes and invalid inputs return NULL and
// set the state error. name is a NUL-terminated UTF-8 string that only needs to remain valid for the call.
MsObject* msGetAttr(MsState* L, MsObject* obj, const char* name);

// Creates or replaces an instance attribute. Class objects are read-only. Errors are reported through L.
void msSetAttr(MsState* L, MsObject* obj, const char* name, MsObject* value);

// Returns whether obj has name without allocating a bound method. Invalid input returns false and sets an error.
bool msHasAttr(MsState* L, MsObject* obj, const char* name);

// Deletes an instance attribute. Missing attributes and class-object deletion report errors through L.
void msDelAttr(MsState* L, MsObject* obj, const char* name);

#endif  // MSLANG_INCLUDE_MSLANG_OBJECT_H_
