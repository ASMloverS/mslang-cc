#ifndef MSLANG_INCLUDE_MSLANG_CONTAINER_H_
#define MSLANG_INCLUDE_MSLANG_CONTAINER_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

// Returns the element or byte count of a list, dict, or string. Unsupported input returns -1 and sets L's error.
MS_API int64_t msLen(MsState* L, MsObject* container);

// Returns a list element, accepting negative indices from the tail. Invalid input or indices return NULL through L.
MS_API MsObject* msListGet(MsState* L, MsObject* list, int64_t index);

// Replaces a list element, accepting negative indices from the tail. Invalid input sets L's error.
MS_API void msListSet(MsState* L, MsObject* list, int64_t index, MsObject* v);

// Appends v to list. Root list and v across this allocating call; invalid input or OOM sets L's error.
MS_API void msListAppend(MsState* L, MsObject* list, MsObject* v);

// Returns the value for key, or nil when absent. Invalid input or lookup failure returns NULL and sets L's error.
MS_API MsObject* msDictGet(MsState* L, MsObject* dict, MsObject* key);

// Inserts or replaces a dict entry. Root all objects across this allocating call; failures set L's error.
MS_API void msDictSet(MsState* L, MsObject* dict, MsObject* key, MsObject* v);

// Returns whether key is present. Invalid or unhashable input returns false and sets L's error.
MS_API bool msDictContains(MsState* L, MsObject* dict, MsObject* key);

// Deletes key from dict. Invalid input, an unhashable key, or a missing key sets L's error.
MS_API void msDictDelete(MsState* L, MsObject* dict, MsObject* key);

// Concatenates two strings. Root the result before subsequent allocation; invalid input or OOM returns NULL.
MS_API MsObject* msStrConcat(MsState* L, MsObject* a, MsObject* b);

#endif  // MSLANG_INCLUDE_MSLANG_CONTAINER_H_
