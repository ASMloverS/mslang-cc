#ifndef MSLANG_INCLUDE_MSLANG_CONTAINER_H_
#define MSLANG_INCLUDE_MSLANG_CONTAINER_H_

#include <stdint.h>

#include <mslang/state.h>

typedef struct MsObject MsObject;

// Returns the number of elements or bytes in a list, dict, or string. Returns -1 for a null or unsupported
// container and sets an error when L is non-NULL. L and container must belong to the same runtime state.
int64_t msLen(MsState* L, MsObject* container);

// Returns the list element at index, accepting negative indices from the tail. The returned object remains owned by
// L and must be rooted before a subsequent allocation. Invalid arguments and out-of-range indices return NULL and
// set an error when L is non-NULL.
MsObject* msListGet(MsState* L, MsObject* list, int64_t index);

// Replaces the list element at index, accepting negative indices from the tail. list and value must be non-NULL,
// owned by L, and rooted for the call. Invalid arguments and out-of-range indices set an error when L is non-NULL.
void msListSet(MsState* L, MsObject* list, int64_t index, MsObject* value);

// Appends value to list, growing its storage as needed. list and value must be non-NULL, owned by L, and rooted for
// the call. Invalid arguments and allocation failure set an error when L is non-NULL.
void msListAppend(MsState* L, MsObject* list, MsObject* value);

#endif  // MSLANG_INCLUDE_MSLANG_CONTAINER_H_
