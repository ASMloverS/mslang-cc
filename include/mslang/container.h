#ifndef MSLANG_INCLUDE_MSLANG_CONTAINER_H_
#define MSLANG_INCLUDE_MSLANG_CONTAINER_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

typedef struct MsObject MsObject;

// Creates an empty list with storage reserved for capacity elements. capacity must be non-negative. The returned
// object is owned by L and must be rooted before a subsequent allocation. Invalid capacity and allocation failure
// return NULL and set an error when L is non-NULL.
MsObject* msNewList(MsState* L, int64_t capacity);

// Creates an empty dict. The returned object is owned by L and must be rooted before a subsequent allocation.
// Allocation failure returns NULL and sets an error when L is non-NULL.
MsObject* msNewDict(MsState* L);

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

// Returns the value associated with key in dict, or nil when the key is absent. dict and key must be non-NULL, owned
// by L, and rooted for the call. The returned object remains owned by L and must be rooted before a subsequent
// allocation. Invalid arguments, an unhashable key, and allocation failure return NULL and set an error when L is
// non-NULL.
MsObject* msDictGet(MsState* L, MsObject* dict, MsObject* key);

// Inserts or replaces the value associated with key in dict without changing key order. dict, key, and value must be
// non-NULL, owned by L, and rooted for the call. Invalid arguments, an unhashable key, and allocation failure set an
// error when L is non-NULL.
void msDictSet(MsState* L, MsObject* dict, MsObject* key, MsObject* value);

// Returns whether key is present in dict. dict and key must be non-NULL, owned by L, and rooted for the call. Invalid
// arguments and unhashable keys return false and set an error when L is non-NULL; callers must check the error state
// to distinguish these failures from an absent key.
bool msDictContains(MsState* L, MsObject* dict, MsObject* key);

// Deletes key and its value from dict without changing the order of other entries. dict and key must be non-NULL,
// owned by L, and rooted for the call. Invalid arguments, an unhashable key, and a missing key set an error when L is
// non-NULL.
void msDictDelete(MsState* L, MsObject* dict, MsObject* key);

#endif  // MSLANG_INCLUDE_MSLANG_CONTAINER_H_
