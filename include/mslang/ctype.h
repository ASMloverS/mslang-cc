#ifndef MSLANG_INCLUDE_MSLANG_CTYPE_H_
#define MSLANG_INCLUDE_MSLANG_CTYPE_H_

#include <stddef.h>

#include <mslang/module.h>
#include <mslang/state.h>

typedef struct {
  const char* name;
  size_t instanceSize;
  MsCFunction init;
  void (*finalize)(MsObject* obj);
  MsObject* (*toString)(MsState* L, MsObject* obj);
  const MsMethodDef* methods;
} MsTypeDef;

// Defines a state-owned script-visible C type and roots it in L's type registry. The definition and method strings are
// copied as needed. Returns NULL and sets L's error for invalid definitions or allocation failure.
MS_API MsObject* msDefineType(MsState* L, const MsTypeDef* def);

// Returns the zero-initialized inline data area of a C type instance. The area has the registered instanceSize, is
// aligned for max_align_t, and is owned by the instance. Passing any other object is a programming error and returns
// NULL in release builds.
MS_API void* msCInstanceData(MsObject* instance);

#endif  // MSLANG_INCLUDE_MSLANG_CTYPE_H_
