#ifndef MSLANG_SRC_OBJECT_MS_OBJECT_H_
#define MSLANG_SRC_OBJECT_MS_OBJECT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/error.h>

#include "core/ms_common.h"
#include "gc/ms_gc.h"

struct MsProto;
struct MsString;

// Type tags: order and names match 08-vm-internals section 3. MS_TYPE_COUNT
// is a sentinel, not a tag (21 heap tags total).
typedef enum {
  MS_TYPE_NIL, MS_TYPE_BOOL, MS_TYPE_INT, MS_TYPE_FLOAT,
  MS_TYPE_STRING, MS_TYPE_BYTES, MS_TYPE_LIST, MS_TYPE_TUPLE,
  MS_TYPE_DICT, MS_TYPE_SET, MS_TYPE_FUNCTION, MS_TYPE_CLASS,
  MS_TYPE_INSTANCE, MS_TYPE_MODULE, MS_TYPE_CHANNEL, MS_TYPE_COROUTINE,
  MS_TYPE_ITERATOR, MS_TYPE_BOUND_METHOD, MS_TYPE_C_FUNCTION,
  MS_TYPE_C_TYPE, MS_TYPE_RANGE,
  MS_TYPE_COUNT,
  MS_TYPE_PROTO
} MsObjTag;

struct MsObjectHeader {
  struct MsType* type;       // heap objects: never NULL; internal protos: NULL
  uint8_t tag;               // MsObjTag, cached for O(1) dispatch
  uint8_t markColor;         // MsGcColor
  struct MsObject* gcNext;   // next node in the GC's all-objects list
};

struct MsObject {
  struct MsObjectHeader header;
};

struct MsBool {
  struct MsObjectHeader header;
  bool value;
};

typedef enum {
  MS_INT_WORD,
  MS_INT_BIG
} MsIntRepr;

struct MsInt {
  struct MsObjectHeader header;
  MsIntRepr repr;
  int64_t value;             // machine-word inline storage
};

struct MsFloat {
  struct MsObjectHeader header;
  double value;              // IEEE 754 double
};

#define MS_TYPE_FLAG_SCRIPT_CLASS 0x1u
#define MS_TYPE_FLAG_EXCEPTION 0x2u

// Builtin type object; user-defined classes embed this as their first member.
struct MsType {
  struct MsObjectHeader header;   // tag == MS_TYPE_CLASS; type == &heap->types[MS_TYPE_CLASS]
  struct MsString* name;          // interned type name ("int", "str", ...)
  struct MsType* base;
  uint32_t flags;
};

#define MS_INT_CACHE_MIN (-256)
#define MS_INT_CACHE_MAX 4095
#define MS_INT_CACHE_SIZE (MS_INT_CACHE_MAX - MS_INT_CACHE_MIN + 1)   // 4352

struct MsHeap {
  MsState* state;                         // owning state and its GC; never NULL after initialization
  struct MsObject nilObject;              // the nil singleton
  struct MsBool trueObject;               // the true singleton
  struct MsBool falseObject;              // the false singleton
  struct MsInt intCache[MS_INT_CACHE_SIZE];        // small-int residency, embedded
  struct MsType types[MS_TYPE_COUNT];              // builtin type objects, embedded
  struct MsString** internSlots;          // short-string intern table, msAlloc'd bucket array
  size_t internCap;                       // bucket count, power of two
  size_t internLen;                       // interned string count
};

_Static_assert(MS_TYPE_COUNT == 21, "MsObjTag must carry exactly 21 type tags");
#if UINTPTR_MAX == UINT64_MAX
_Static_assert(sizeof(struct MsObjectHeader) == 24,
               "the cached tag must not grow the 24-byte header on 64-bit");
#endif

// Call once on an uninitialized (or destroyed) heap; double-init leaks.
// MS_ERROR_OOM leaves *heap zeroed. L owns the heap and its GC.
MsResult msHeapInit(MsState* L, struct MsHeap* heap);

// Frees every linked object, then the intern buckets. NULL or zeroed heap is a no-op.
void msHeapDestroy(struct MsHeap* heap);

// Core allocation: initializes the header and registers the object with the
// owning state's GC. Returns NULL on OOM. All concrete constructors funnel
// through here; direct msAlloc of objects is forbidden outside this module.
struct MsObject* msObjectAlloc(struct MsHeap* heap, MsObjTag tag, size_t size);

// Marks every child of obj without recursive object-graph traversal.
MsResult msObjTraverse(MsState* L, struct MsObject* obj);
MsResult msObjTraverseProto(struct MsGc* gc, struct MsProto* proto);

// Returns the accounted object allocation size, excluding auxiliary buffers.
size_t msObjSize(MsState* L, const struct MsObject* obj);

// Releases payload storage and the object itself. The caller unlinks obj.
void msObjFree(MsState* L, struct MsObject* obj);

// Unlinks obj from the all-objects list and frees it (also removing interned
// strings from the intern table). Used by constructors that fail after GC
// registration; normal unreachable objects are reclaimed by msGcSweep.
void msObjectFree(struct MsHeap* heap, struct MsObject* obj);

// Singleton accessors (per-heap; no mutable globals).
struct MsObject* msHeapNil(struct MsHeap* heap);
struct MsObject* msHeapBool(struct MsHeap* heap, bool value);

// Int constructor: values in [MS_INT_CACHE_MIN, MS_INT_CACHE_MAX] return the
// resident cache entry (same pointer every time); others allocate via
// msObjectAlloc. Returns NULL on OOM.
struct MsInt* msIntNew(struct MsHeap* heap, int64_t value);

struct MsFloat* msFloatNew(struct MsHeap* heap, double value);

// Accessors take the boxed base pointer so the VM fast path (task 08) needs
// no downcast. Wrong-tag input is a programming error (MS_ASSERT in debug).
bool msIntIsWord(const struct MsObject* obj);        // machine-word int form
int64_t msIntWordValue(const struct MsObject* obj);  // valid only when msIntIsWord holds
double msFloatValue(const struct MsObject* obj);
bool msBoolValue(const struct MsObject* obj);

static inline MsObjTag msObjectTag(const struct MsObject* obj) {
  return (MsObjTag)obj->header.tag;
}

struct MsType* msHeapType(struct MsHeap* heap, MsObjTag tag);     // &heap->types[tag]
const char* msTypeTagName(MsObjTag tag);                          // static name table

// Runtime value equality per 02-types section 6. L propagates nested dict
// lookup errors and must be non-NULL when comparing containers.
bool msObjectValueEquals(MsState* L, const struct MsObject* a, const struct MsObject* b);

// Hash consistent with msObjectValueEquals: equal values hash equal.
// Returns false and sets TypeError for unsupported tags.
bool msObjectHash(MsState* L, const struct MsObject* obj, uint32_t* out);
uint32_t msObjectHashMix64(uint64_t value);

// Truthiness per 02-types section 2: nil, false, numeric zero and empty
// strings, lists and dicts are falsy. Heap objects of other tags are truthy.
bool msObjectIsTruthy(const struct MsObject* obj);

#endif  // MSLANG_SRC_OBJECT_MS_OBJECT_H_
