#ifndef MSLANG_INCLUDE_MSLANG_OBJECT_H_
#define MSLANG_INCLUDE_MSLANG_OBJECT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/state.h>

typedef struct MsObject MsObject;

// Public value tags; internal implementation tags are intentionally not exposed.
typedef enum {
  MS_TYPE_NIL,
  MS_TYPE_BOOL,
  MS_TYPE_INT,
  MS_TYPE_FLOAT,
  MS_TYPE_STR,
  MS_TYPE_LIST,
  MS_TYPE_DICT,
  MS_TYPE_FUNCTION,
  MS_TYPE_C_FUNCTION,
  MS_TYPE_CLASS,
  MS_TYPE_INSTANCE,
  MS_TYPE_MODULE
} MsTypeTag;

// Returns the nil singleton for L. L must be non-NULL; no allocation or rooting is required.
MS_API MsObject* msNewNil(MsState* L);

// Returns L's true or false singleton. L must be non-NULL; no allocation or rooting is required.
MS_API MsObject* msNewBool(MsState* L, bool v);

// Boxes v as an int. Root the result before subsequent allocation; NULL reports allocation failure through L.
MS_API MsObject* msNewInt(MsState* L, int64_t v);

// Parses an optional leading '-' followed by digits in base 2..36, without a prefix, underscores, or whitespace.
// Root the result; malformed input raises ValueError, and OOM returns NULL through L.
MS_API MsObject* msNewIntFromString(MsState* L, const char* text, int64_t base);

// Boxes v as a float. Root the result before subsequent allocation; NULL reports allocation failure through L.
MS_API MsObject* msNewFloat(MsState* L, double v);

// Creates a string from NUL-terminated UTF-8. Root the result; NULL reports invalid input or allocation failure.
MS_API MsObject* msNewString(MsState* L, const char* utf8);

// Creates a string from len bytes, including embedded NUL bytes. Root the result; NULL reports failure through L.
MS_API MsObject* msNewStringN(MsState* L, const char* data, size_t len);

// Creates an empty list with reserved capacity. Root the result; invalid capacity or OOM returns NULL through L.
MS_API MsObject* msNewList(MsState* L, int64_t capacity);

// Creates an empty dict. Root the result before subsequent allocation; OOM returns NULL and sets L's error.
MS_API MsObject* msNewDict(MsState* L);

// Returns obj's public type tag. This query does not allocate or modify an interpreter state.
MS_API MsTypeTag msTypeOf(MsObject* obj);

// Returns whether obj is nil. This query does not allocate or modify an interpreter state.
MS_API bool msIsNil(MsObject* obj);

// Returns whether obj is an instance of classObj or one of its subclasses. Invalid classObj raises TypeError and
// returns false. This query does not allocate except for error construction.
MS_API bool msIsInstance(MsState* L, MsObject* obj, MsObject* classObj);

// Returns obj's language truth value. Invalid input returns false and reports an error through L.
MS_API bool msAsBool(MsState* L, MsObject* obj);

// Converts obj to int64_t. Inconvertible input raises TypeError, big-int overflow raises OverflowError;
// returns 0 on error.
MS_API int64_t msAsInt(MsState* L, MsObject* obj);

// Converts obj to double. Inconvertible input raises TypeError and returns 0.0; check L's error state.
MS_API double msAsFloat(MsState* L, MsObject* obj);

// Returns a string object's internal NUL-terminated buffer, valid until the next allocation. Exceptions return their
// formatted TypeName: message text. Other types return NULL and raise TypeError. L owns the buffer; do not free it.
MS_API const char* msAsCString(MsState* L, MsObject* obj);

// Returns a string object's byte length, including bytes after embedded NULs. This query does not allocate.
MS_API size_t msStringLen(MsObject* strObj);

#endif  // MSLANG_INCLUDE_MSLANG_OBJECT_H_
