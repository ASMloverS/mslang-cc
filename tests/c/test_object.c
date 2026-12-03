#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <mslang/call.h>
#include <mslang/container.h>

#include "core/ms_memory.h"
#include "ms_test.h"
#include "object/ms_bigint.h"
#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_exception.h"
#include "object/ms_iterator.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

static MsObject* (*const msTestNewList)(MsState*, int64_t) = msNewList;
static MsObject* (*const msTestNewDict)(MsState*) = msNewDict;

MS_TEST(object, typeTagCountIs21) {
  MS_ASSERT_EQ(21, MS_TYPE_COUNT);
}

MS_TEST(object, typeTagNamesCompleteDistinctOrdered) {
  static const char* const expected[MS_TYPE_COUNT] = {
    "MS_TYPE_NIL", "MS_TYPE_BOOL", "MS_TYPE_INT", "MS_TYPE_FLOAT",
    "MS_TYPE_STRING", "MS_TYPE_BYTES", "MS_TYPE_LIST", "MS_TYPE_TUPLE",
    "MS_TYPE_DICT", "MS_TYPE_SET", "MS_TYPE_FUNCTION", "MS_TYPE_CLASS",
    "MS_TYPE_INSTANCE", "MS_TYPE_MODULE", "MS_TYPE_CHANNEL", "MS_TYPE_COROUTINE",
    "MS_TYPE_ITERATOR", "MS_TYPE_BOUND_METHOD", "MS_TYPE_C_FUNCTION",
    "MS_TYPE_C_TYPE", "MS_TYPE_RANGE"
  };
  for (int i = 0; i < (int)MS_TYPE_COUNT; ++i) {
    const char* name = msTypeTagName((MsObjTag)i);
    MS_ASSERT_TRUE(name != NULL);
    MS_ASSERT_TRUE(strlen(name) > 0);
    MS_ASSERT_TRUE(strcmp(name, expected[i]) == 0);
    for (int j = i + 1; j < (int)MS_TYPE_COUNT; ++j) {
      MS_ASSERT_TRUE(strcmp(name, msTypeTagName((MsObjTag)j)) != 0);
    }
  }
  MS_ASSERT_TRUE(strcmp(msTypeTagName((MsObjTag)MS_TYPE_COUNT), "MS_TYPE_INVALID") == 0);
  MS_ASSERT_TRUE(strcmp(msTypeTagName((MsObjTag)-1), "MS_TYPE_INVALID") == 0);
}

MS_TEST(object, internalProtoTagIsOutsideHeapTypes) {
  MS_ASSERT_EQ(21, MS_TYPE_COUNT);
  MS_ASSERT_TRUE(MS_TYPE_PROTO > MS_TYPE_COUNT);
  MS_ASSERT_TRUE(strcmp(msTypeTagName(MS_TYPE_PROTO), "MS_TYPE_PROTO") == 0);
  MS_ASSERT_TRUE(strcmp(msTypeTagName(MS_TYPE_COUNT), "MS_TYPE_INVALID") == 0);
}

MS_TEST(object, allocLinksIntoAllObjectsList) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  struct MsObject* a = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  struct MsObject* b = msObjectAlloc(heap, MS_TYPE_FLOAT, sizeof(struct MsFloat));
  MS_ASSERT_TRUE(a != NULL && b != NULL);
  MS_ASSERT_TRUE(L->gc.allObjects == b);          // LIFO head insertion
  MS_ASSERT_TRUE(b->header.gcNext == a);
  MS_ASSERT_TRUE(a->header.gcNext == NULL);
  MS_ASSERT_EQ(2, (long long)L->gc.objectCount);
  MS_ASSERT_TRUE(a->header.type == &heap->types[MS_TYPE_INT]);
  MS_ASSERT_EQ(MS_TYPE_INT, a->header.tag);
  MS_ASSERT_EQ(MS_GC_WHITE, a->header.markColor);
  MS_ASSERT_TRUE(b->header.type == &heap->types[MS_TYPE_FLOAT]);
  MS_ASSERT_EQ(MS_TYPE_FLOAT, b->header.tag);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, freeUnlinksHeadMidTail) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  struct MsObject* a = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  struct MsObject* b = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  struct MsObject* c = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  struct MsObject* d = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  MS_ASSERT_TRUE(a != NULL && b != NULL && c != NULL && d != NULL);  // list: d -> c -> b -> a
  MS_ASSERT_EQ(4, (long long)L->gc.objectCount);
  msObjectFree(heap, d);                        // head
  MS_ASSERT_TRUE(L->gc.allObjects == c);
  MS_ASSERT_EQ(3, (long long)L->gc.objectCount);
  msObjectFree(heap, b);                        // middle
  MS_ASSERT_TRUE(c->header.gcNext == a);
  MS_ASSERT_EQ(2, (long long)L->gc.objectCount);
  msObjectFree(heap, a);                        // tail
  MS_ASSERT_TRUE(c->header.gcNext == NULL);
  MS_ASSERT_EQ(1, (long long)L->gc.objectCount);
  msObjectFree(heap, c);                        // only node
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_EQ(0, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, allocOomReturnsNull) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  msMemSetFailAfter(0);
  struct MsObject* obj = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(obj == NULL);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_EQ(0, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, heapDestroyNullAndZeroedSafe) {
  msMemResetStats();
  msHeapDestroy(NULL);
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_EQ(0, (long long)L->gc.objectCount);
  heap->state = L;
  struct MsObject* obj = msObjectAlloc(heap, MS_TYPE_NIL, sizeof(struct MsObject));
  MS_ASSERT_TRUE(obj != NULL);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);                          // double destroy is a no-op
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_EQ(0, (long long)L->gc.objectCount);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, allocMinimumSizeIsBaseObject) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  struct MsObject* obj = msObjectAlloc(heap, MS_TYPE_NIL, sizeof(struct MsObject));
  MS_ASSERT_TRUE(obj != NULL);
  MS_ASSERT_EQ(1, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, freeUnlinkedObjectIsIgnored) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  memset(heap, 0, sizeof(*heap));
  heap->state = L;
  struct MsObject* a = msObjectAlloc(heap, MS_TYPE_INT, sizeof(struct MsInt));
  MS_ASSERT_TRUE(a != NULL);
  struct MsObject stranger;
  memset(&stranger, 0, sizeof(stranger));        // never linked
#ifdef NDEBUG
  msObjectFree(heap, &stranger);                // must not touch list, count, or the stranger
#endif
  MS_ASSERT_TRUE(L->gc.allObjects == a);
  MS_ASSERT_EQ(1, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, heapInitDestroyNoLeaks) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);       // destroy re-zeroes
  MS_ASSERT_TRUE(heap->internSlots == NULL);
}

MS_TEST(object, heapInitOomLeavesHeapZeroed) {
  // Failure on the intern bucket allocation.
  msMemResetStats();
  msMemSetFailAfter(0);
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_ERROR_OOM, msHeapInit(L, heap));
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_TRUE(heap->internSlots == NULL);
  MS_ASSERT_EQ(0, (long long)heap->internCap);
  MS_ASSERT_EQ(0, (long long)L->gc.objectCount);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
  // Failure on the first type-name string: buckets freed by rollback.
  msMemResetStats();
  msMemSetFailAfter(1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msHeapInit(L, heap));
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_TRUE(heap->internSlots == NULL);
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
  // Mid-loop rollback: buckets + 9 names succeed, the 10th name fails; the
  // partially populated name set must be freed and *heap re-zeroed.
  msMemResetStats();
  msMemSetFailAfter(10);
  MS_ASSERT_EQ(MS_ERROR_OOM, msHeapInit(L, heap));
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(L->gc.allObjects == NULL);
  MS_ASSERT_TRUE(heap->internSlots == NULL);
  MS_ASSERT_EQ(0, (long long)heap->internCap);
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, typeObjectsCompleteAndSelfReferential) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  for (int i = 0; i < (int)MS_TYPE_COUNT; ++i) {
    struct MsType* t = msHeapType(heap, (MsObjTag)i);
    MS_ASSERT_TRUE(t == &heap->types[i]);
    MS_ASSERT_EQ(MS_TYPE_CLASS, t->header.tag);
    MS_ASSERT_TRUE(t->header.type == &heap->types[MS_TYPE_CLASS]);
    MS_ASSERT_EQ(MS_GC_BLACK, t->header.markColor);
    MS_ASSERT_TRUE(t->header.gcNext == NULL);    // not on the all-objects list
    MS_ASSERT_TRUE(t->name != NULL);
    MS_ASSERT_EQ(MS_TYPE_STRING, t->name->header.tag);
    for (int j = i + 1; j < (int)MS_TYPE_COUNT; ++j) {
      MS_ASSERT_TRUE(t != &heap->types[j]);       // 20 distinct type objects
    }
  }
  // Name spot checks per 02-types section 1.
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_NIL].name), "NilType") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_BOOL].name), "bool") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_INT].name), "int") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_FLOAT].name), "float") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_STRING].name), "str") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_BYTES].name), "bytes") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_LIST].name), "list") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_TUPLE].name), "tuple") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_DICT].name), "dict") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_SET].name), "set") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_FUNCTION].name), "function") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_CLASS].name), "type") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_INSTANCE].name), "instance") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_MODULE].name), "module") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_CHANNEL].name), "chan") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_COROUTINE].name), "coroutine") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_ITERATOR].name), "iterator") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_BOUND_METHOD].name), "bound method") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_C_FUNCTION].name), "cfunction") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_C_TYPE].name), "ctype") == 0);
  MS_ASSERT_TRUE(strcmp(msStringData(heap->types[MS_TYPE_RANGE].name), "range") == 0);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, permanentObjectsNotLinked) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  // Exactly the 21 interned type names are linked heap objects after init.
  MS_ASSERT_EQ(21, (long long)L->gc.objectCount);
  MS_ASSERT_EQ(21, (long long)heap->internLen);
  // Singletons and cache entries: black, unlinked, do not change objectCount.
  MS_ASSERT_EQ(MS_GC_BLACK, heap->nilObject.header.markColor);
  MS_ASSERT_TRUE(heap->nilObject.header.gcNext == NULL);
  MS_ASSERT_EQ(MS_TYPE_NIL, heap->nilObject.header.tag);
  MS_ASSERT_TRUE(heap->nilObject.header.type == &heap->types[MS_TYPE_NIL]);
  MS_ASSERT_EQ(MS_GC_BLACK, heap->trueObject.header.markColor);
  MS_ASSERT_EQ(MS_GC_BLACK, heap->falseObject.header.markColor);
  MS_ASSERT_TRUE(heap->trueObject.header.gcNext == NULL);
  MS_ASSERT_TRUE(heap->trueObject.value);
  MS_ASSERT_TRUE(!heap->falseObject.value);
  MS_ASSERT_EQ(MS_GC_BLACK, heap->intCache[0].header.markColor);
  MS_ASSERT_EQ(MS_GC_BLACK, heap->intCache[MS_INT_CACHE_SIZE - 1].header.markColor);
  MS_ASSERT_EQ(-256, (long long)heap->intCache[0].value);
  MS_ASSERT_EQ(4095, (long long)heap->intCache[MS_INT_CACHE_SIZE - 1].value);
  MS_ASSERT_TRUE(heap->intCache[0].header.gcNext == NULL);
  MS_ASSERT_TRUE(heap->intCache[0].header.type == &heap->types[MS_TYPE_INT]);
  MS_ASSERT_EQ(21, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static uint64_t msTestDoubleBits(double v) {
  uint64_t bits;
  memcpy(&bits, &v, sizeof(bits));
  return bits;
}

MS_TEST(object, singletonAccessorsIdentity) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  MS_ASSERT_TRUE(msHeapNil(heap) == msHeapNil(heap));
  MS_ASSERT_TRUE(msHeapNil(heap) == &heap->nilObject);
  MS_ASSERT_TRUE(msHeapBool(heap, true) == msHeapBool(heap, true));
  MS_ASSERT_TRUE(msHeapBool(heap, false) == msHeapBool(heap, false));
  MS_ASSERT_TRUE(msHeapBool(heap, true) != msHeapBool(heap, false));
  MS_ASSERT_TRUE(msHeapBool(heap, true) != msHeapNil(heap));
  size_t countBefore = L->gc.objectCount;
  msHeapNil(heap);
  msHeapBool(heap, true);
  MS_ASSERT_EQ((long long)countBefore, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, intCacheIdentityAtBoundaries) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  size_t countBefore = L->gc.objectCount;
  int64_t cached[] = {-256, 0, 4095};
  for (size_t i = 0; i < sizeof(cached) / sizeof(cached[0]); ++i) {
    struct MsInt* a = msIntNew(heap, cached[i]);
    struct MsInt* b = msIntNew(heap, cached[i]);
    MS_ASSERT_TRUE(a == b);                      // resident: same pointer
    MS_ASSERT_EQ(cached[i], (long long)a->value);
    MS_ASSERT_EQ(MS_TYPE_INT, a->header.tag);
    MS_ASSERT_EQ(MS_GC_BLACK, a->header.markColor);
  }
  MS_ASSERT_EQ((long long)countBefore, (long long)L->gc.objectCount);  // cache hits never allocate
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, intUncachedAllocates) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  int64_t uncached[] = {-257, 4096, INT64_MIN, INT64_MAX};
  size_t countBefore = L->gc.objectCount;
  for (size_t i = 0; i < sizeof(uncached) / sizeof(uncached[0]); ++i) {
    struct MsInt* a = msIntNew(heap, uncached[i]);
    struct MsInt* b = msIntNew(heap, uncached[i]);
    MS_ASSERT_TRUE(a != NULL && b != NULL);
    MS_ASSERT_TRUE(a != b);                      // fresh allocation each time
    MS_ASSERT_EQ(uncached[i], (long long)a->value);
    MS_ASSERT_EQ(MS_GC_WHITE, a->header.markColor);
  }
  MS_ASSERT_EQ((long long)(countBefore + 8), (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, intAccessorsRoundtrip) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  struct MsInt* cached = msIntNew(heap, 42);
  struct MsInt* fresh = msIntNew(heap, 5000);
  MS_ASSERT_TRUE(fresh != NULL);
  MS_ASSERT_TRUE(msIntIsWord((struct MsObject*)cached));
  MS_ASSERT_TRUE(msIntIsWord((struct MsObject*)fresh));
  MS_ASSERT_EQ(42, (long long)msIntWordValue((struct MsObject*)cached));
  MS_ASSERT_EQ(5000, (long long)msIntWordValue((struct MsObject*)fresh));
  MS_ASSERT_EQ(MS_TYPE_INT, msObjectTag((struct MsObject*)cached));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, intNewOomReturnsNull) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  size_t countBefore = L->gc.objectCount;
  msMemSetFailAfter(0);
  struct MsInt* obj = msIntNew(heap, 5000);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(obj == NULL);
  MS_ASSERT_EQ((long long)countBefore, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, floatRoundtripPreservesBits) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  double values[] = {0.0, -0.0, 3.14, -2.5e300, INFINITY, -INFINITY, NAN};
  for (size_t i = 0; i < sizeof(values) / sizeof(values[0]); ++i) {
    struct MsFloat* f = msFloatNew(heap, values[i]);
    MS_ASSERT_TRUE(f != NULL);
    MS_ASSERT_EQ(MS_TYPE_FLOAT, f->header.tag);
    MS_ASSERT_TRUE(f->header.type == &heap->types[MS_TYPE_FLOAT]);
    MS_ASSERT_EQ((long long)msTestDoubleBits(values[i]),
                 (long long)msTestDoubleBits(msFloatValue((struct MsObject*)f)));
  }
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, boolValueAccessor) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  MS_ASSERT_TRUE(msBoolValue(msHeapBool(heap, true)));
  MS_ASSERT_TRUE(!msBoolValue(msHeapBool(heap, false)));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, floatNewOomReturnsNull) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  size_t countBefore = L->gc.objectCount;
  msMemSetFailAfter(0);
  struct MsFloat* obj = msFloatNew(heap, 1.5);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(obj == NULL);
  MS_ASSERT_EQ((long long)countBefore, (long long)L->gc.objectCount);
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, valueEqualsScalars) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  struct MsObject* nilA = msHeapNil(heap);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, nilA, nilA));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, msHeapBool(heap, true), msHeapBool(heap, true)));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, msHeapBool(heap, true), msHeapBool(heap, false)));
  struct MsInt* i42a = msIntNew(heap, 5000);    // uncached: distinct objects, equal value
  struct MsInt* i42b = msIntNew(heap, 5000);
  struct MsInt* i43 = msIntNew(heap, 5001);
  struct MsFloat* f42 = msFloatNew(heap, 5000.0);
  MS_ASSERT_TRUE(i42a != i42b);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)i42a, (struct MsObject*)i42b));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)i42a, (struct MsObject*)i43));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)i42a, (struct MsObject*)f42));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)f42, (struct MsObject*)i42a));
  struct MsFloat* fHalf = msFloatNew(heap, 5000.5);
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)i42a, (struct MsObject*)fHalf));
  struct MsObject* trueObject = msHeapBool(heap, true);
  struct MsObject* falseObject = msHeapBool(heap, false);
  struct MsObject* oneObject = (struct MsObject*)msIntNew(heap, 1);
  struct MsObject* zeroObject = (struct MsObject*)msIntNew(heap, 0);
  struct MsObject* oneFloat = (struct MsObject*)msFloatNew(heap, 1.0);
  struct MsObject* zeroFloat = (struct MsObject*)msFloatNew(heap, 0.0);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, trueObject, oneObject));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, oneObject, trueObject));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, trueObject, oneFloat));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, oneFloat, trueObject));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, falseObject, zeroObject));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, zeroObject, falseObject));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, falseObject, zeroFloat));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, zeroFloat, falseObject));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, trueObject, zeroObject));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, falseObject, oneFloat));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, valueEqualsNaNAndIdentity) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  struct MsFloat* nanA = msFloatNew(heap, NAN);
  struct MsFloat* nanB = msFloatNew(heap, NAN);
  MS_ASSERT_TRUE(nanA != nanB);
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)nanA, (struct MsObject*)nanB));
  // NaN is unequal even to itself (02-types section 3.2); the identity fast
  // path must not override that, but still works for ordinary floats.
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)nanA, (struct MsObject*)nanA));
  struct MsFloat* ordinary = msFloatNew(heap, 1.5);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)ordinary, (struct MsObject*)ordinary));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, valueEqualsStringAndCrossTag) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  char buf[41];
  memset(buf, 'z', 40);
  buf[40] = '\0';
  struct MsString* s1 = msStringNew(heap, buf, 40);   // long: not interned
  struct MsString* s2 = msStringNew(heap, buf, 40);
  MS_ASSERT_TRUE(s1 != s2);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)s1, (struct MsObject*)s2));
  struct MsString* other = msStringFromCStr(heap, "short-str");
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)s1, (struct MsObject*)other));
  struct MsInt* i1 = msIntNew(heap, 1);
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)i1, (struct MsObject*)other));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)other, (struct MsObject*)i1));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, NULL, (struct MsObject*)i1));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)i1, NULL));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static uint32_t msTestObjectHash(MsState* L, const struct MsObject* obj) {
  uint32_t hash = 0;
  MS_ASSERT_TRUE(msObjectHash(L, obj, &hash));
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
  return hash;
}

MS_TEST(object, hashConsistentWithEquals) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsHeap* heap = &L->heap;
  struct MsInt* i42 = msIntNew(heap, 5000);
  struct MsFloat* f42 = msFloatNew(heap, 5000.0);
  struct MsFloat* fNeg7 = msFloatNew(heap, -7.0);
  struct MsInt* iNeg7 = msIntNew(heap, -7);
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)i42),
               (long long)msTestObjectHash(L, (struct MsObject*)f42));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)iNeg7),
               (long long)msTestObjectHash(L, (struct MsObject*)fNeg7));
  char buf[41];
  memset(buf, 'q', 40);
  buf[40] = '\0';
  struct MsString* s1 = msStringNew(heap, buf, 40);
  struct MsString* s2 = msStringNew(heap, buf, 40);
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)s1),
               (long long)msTestObjectHash(L, (struct MsObject*)s2));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapBool(heap, true)),
               (long long)msTestObjectHash(L, msHeapBool(heap, true)));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapBool(heap, true)),
               (long long)msTestObjectHash(L, (struct MsObject*)msIntNew(heap, 1)));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapBool(heap, true)),
               (long long)msTestObjectHash(L, (struct MsObject*)msFloatNew(heap, 1.0)));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapBool(heap, false)),
               (long long)msTestObjectHash(L, (struct MsObject*)msIntNew(heap, 0)));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapBool(heap, false)),
               (long long)msTestObjectHash(L, (struct MsObject*)msFloatNew(heap, 0.0)));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, msHeapNil(heap)),
               (long long)msTestObjectHash(L, msHeapNil(heap)));
  struct MsFloat* fHalfA = msFloatNew(heap, 0.5);
  struct MsFloat* fHalfB = msFloatNew(heap, 0.5);
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)fHalfA),
               (long long)msTestObjectHash(L, (struct MsObject*)fHalfB));
  struct MsInt* iZero = msIntNew(heap, 0);
  struct MsFloat* fNegZero2 = msFloatNew(heap, -0.0);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)iZero, (struct MsObject*)fNegZero2));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)iZero),
               (long long)msTestObjectHash(L, (struct MsObject*)fNegZero2));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, valueEqualsLargeIntPrecision) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsHeap* heap = &L->heap;
  struct MsInt* big = msIntNew(heap, 9007199254740993LL);
  struct MsFloat* bigF = msFloatNew(heap, 9007199254740992.0);
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)big, (struct MsObject*)bigF));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)bigF, (struct MsObject*)big));
  struct MsInt* e60 = msIntNew(heap, 1152921504606846976LL);
  struct MsFloat* e60F = msFloatNew(heap, 1152921504606846976.0);
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, (struct MsObject*)e60, (struct MsObject*)e60F));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, (struct MsObject*)e60),
               (long long)msTestObjectHash(L, (struct MsObject*)e60F));
  struct MsFloat* huge = msFloatNew(heap, 9223372036854775808.0);
  struct MsInt* iMax = msIntNew(heap, INT64_MAX);
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)huge, (struct MsObject*)iMax));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, (struct MsObject*)iMax, (struct MsObject*)huge));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, truthinessTable) {
  msMemResetStats();
  MsState stackState = {0};
  MsState* L = &stackState;
  struct MsHeap* heap = &L->heap;
  msGcInit(&L->gc);
  MS_ASSERT_EQ(MS_OK, msHeapInit(L, heap));
  MS_ASSERT_TRUE(!msObjectIsTruthy(msHeapNil(heap)));
  MS_ASSERT_TRUE(!msObjectIsTruthy(msHeapBool(heap, false)));
  MS_ASSERT_TRUE(msObjectIsTruthy(msHeapBool(heap, true)));
  MS_ASSERT_TRUE(!msObjectIsTruthy((struct MsObject*)msIntNew(heap, 0)));
  MS_ASSERT_TRUE(msObjectIsTruthy((struct MsObject*)msIntNew(heap, 1)));
  MS_ASSERT_TRUE(msObjectIsTruthy((struct MsObject*)msIntNew(heap, -1)));
  struct MsFloat* fZero = msFloatNew(heap, 0.0);
  struct MsFloat* fNegZero = msFloatNew(heap, -0.0);
  struct MsFloat* fHalf = msFloatNew(heap, 0.5);
  MS_ASSERT_TRUE(!msObjectIsTruthy((struct MsObject*)fZero));
  MS_ASSERT_TRUE(!msObjectIsTruthy((struct MsObject*)fNegZero));
  MS_ASSERT_TRUE(msObjectIsTruthy((struct MsObject*)fHalf));
  MS_ASSERT_TRUE(!msObjectIsTruthy((struct MsObject*)msStringFromCStr(heap, "")));
  MS_ASSERT_TRUE(msObjectIsTruthy((struct MsObject*)msStringFromCStr(heap, "x")));
  // Heap objects of other tags are truthy (type object as the specimen).
  MS_ASSERT_TRUE(msObjectIsTruthy((struct MsObject*)msHeapType(heap, MS_TYPE_CLASS)));
  msHeapDestroy(heap);
  msGcDestroy(&L->gc);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, listNormalizeIndexAndMutation) {
  int64_t normalized = 0;
  MS_ASSERT_TRUE(msListNormalizeIndex(3, -1, &normalized));
  MS_ASSERT_EQ(2, normalized);
  MS_ASSERT_TRUE(!msListNormalizeIndex(3, -4, &normalized));
  MS_ASSERT_TRUE(msListNormalizeIndex(3, 0, &normalized));
  MS_ASSERT_EQ(0, normalized);
  MS_ASSERT_TRUE(!msListNormalizeIndex(3, 3, &normalized));
  MS_ASSERT_TRUE(!msListNormalizeIndex(0, 0, &normalized));
  MS_ASSERT_TRUE(!msListNormalizeIndex(0, -1, &normalized));
  MS_ASSERT_TRUE(!msListNormalizeIndex(3, INT64_MIN, &normalized));

  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsList* list = (struct MsList*)msNewList(L, 0);
  struct MsObject* value = msNewInt(L, 42);
  MS_ASSERT_TRUE(list != NULL && value != NULL);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, list, value));
  MS_ASSERT_TRUE(msListGetValue(L, list, -1) == value);
  struct MsObject* replacement = msNewInt(L, 7);
  MS_ASSERT_EQ(MS_OK, msListSetValue(L, list, 0, replacement));
  MS_ASSERT_TRUE(msListGetValue(L, list, 0) == replacement);
  for (int64_t i = 0; i < 4; ++i) {
    MS_ASSERT_EQ(MS_OK, msListAppendValue(L, list, msNewInt(L, i)));
  }
  MS_ASSERT_EQ(5, msListLen(list));
  MS_ASSERT_EQ(8, list->capacity);
  MS_ASSERT_EQ(MS_OK, msListDelete(L, list, -1));
  MS_ASSERT_EQ(4, msListLen(list));
  MS_ASSERT_EQ(8, list->capacity);
  MS_ASSERT_TRUE(msListGetValue(L, list, 4) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msListSetValue(L, list, 4, value));
  msStateClearError(L);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msListDelete(L, list, -5));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, listInsertAndRemoveOomPreserveItems) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsList* list = (struct MsList*)msNewList(L, 1);
  struct MsObject* first = msNewInt(L, 1);
  struct MsObject* second = msNewInt(L, 2);
  struct MsObject* missing = msNewInt(L, 3);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, list, first));
  struct MsObject** oldItems = list->items;

  msMemSetFailAfter(0);
  MsResult insertResult = msListInsert(L, list, 0, second);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, insertResult);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(list->items == oldItems);
  MS_ASSERT_EQ(1, list->len);
  MS_ASSERT_EQ(1, list->capacity);
  MS_ASSERT_TRUE(list->items[0] == first);
  msStateClearError(L);
  MS_ASSERT_EQ(MS_OK, msListInsert(L, list, 0, second));
  MS_ASSERT_EQ(2, list->len);
  MS_ASSERT_TRUE(list->items[0] == second);
  MS_ASSERT_TRUE(list->items[1] == first);

  msMemSetFailAfter(0);
  bool removed = msListRemove(L, list, missing);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(!removed);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(2, list->len);
  MS_ASSERT_TRUE(list->items[0] == second);
  MS_ASSERT_TRUE(list->items[1] == first);
  msStateClearError(L);
  MS_ASSERT_TRUE(msListRemove(L, list, second));
  MS_ASSERT_EQ(1, list->len);
  MS_ASSERT_TRUE(list->items[0] == first);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictHashStorageGrowthReinsertionAndIteration) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  MS_ASSERT_TRUE(dict != NULL);
  MS_ASSERT_TRUE(dict->entries == NULL && dict->indices == NULL);
  MS_ASSERT_EQ(0, dict->entriesLen);
  MS_ASSERT_EQ(0, dict->used);
  MS_ASSERT_EQ(0, dict->fill);
  MS_ASSERT_EQ(-1, dict->mask);

  struct MsString* keys[12];
  struct MsObject* values[12];
  for (int i = 0; i < 12; ++i) {
    char name[16];
    snprintf(name, sizeof(name), "key_%d", i);
    keys[i] = msStringFromCStr(&L->heap, name);
    if (i < 2) {
      keys[i]->hash = 7;
    }
    values[i] = msNewInt(L, i);
    MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)keys[i], values[i]));
  }
  MS_ASSERT_EQ(12, msDictLen(dict));
  MS_ASSERT_EQ(12, dict->entriesLen);
  MS_ASSERT_EQ(12, dict->fill);
  MS_ASSERT_EQ(31, dict->mask);
  for (int i = 0; i < 12; ++i) {
    MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)keys[i]) == values[i]);
    MS_ASSERT_TRUE(msDictContainsKey(L, dict, (struct MsObject*)keys[i]));
  }
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));

  struct MsDictEntry* entriesBefore = dict->entries;
  struct MsObject* originalKey = dict->entries[3].key;
  values[3] = msNewInt(L, 103);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)keys[3], values[3]));
  MS_ASSERT_TRUE(dict->entries == entriesBefore);
  MS_ASSERT_TRUE(dict->entries[3].key == originalKey);
  MS_ASSERT_TRUE(dict->entries[3].value == values[3]);
  MS_ASSERT_EQ(12, dict->entriesLen);
  MS_ASSERT_EQ(12, dict->fill);

  const int deleted[] = {0, 5, 8};
  for (size_t i = 0; i < sizeof(deleted) / sizeof(deleted[0]); ++i) {
    int index = deleted[i];
    MS_ASSERT_EQ(MS_OK, msDictDeleteKey(L, dict, (struct MsObject*)keys[index]));
    MS_ASSERT_TRUE(dict->entries[index].key == NULL);
    MS_ASSERT_TRUE(dict->entries[index].value == NULL);
    MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)keys[index]) == NULL);
    MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
    MS_ASSERT_TRUE(!msDictContainsKey(L, dict, (struct MsObject*)keys[index]));
    MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
  }
  MS_ASSERT_EQ(9, dict->used);
  MS_ASSERT_EQ(12, dict->fill);
  MS_ASSERT_EQ(12, dict->entriesLen);
  for (int i = 0; i < 12; ++i) {
    if (i != 0 && i != 5 && i != 8) {
      MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)keys[i]) == values[i]);
    }
  }
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msDictDeleteKey(L, dict, (struct MsObject*)keys[0]));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "KeyError") != NULL);
  msStateClearError(L);

  for (size_t i = 0; i < sizeof(deleted) / sizeof(deleted[0]); ++i) {
    int index = deleted[i];
    values[index] = msNewInt(L, 200 + index);
    MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)keys[index], values[index]));
    MS_ASSERT_TRUE(dict->entries[index].key == NULL);
    MS_ASSERT_TRUE(dict->entries[12 + (int64_t)i].key == (struct MsObject*)keys[index]);
  }
  MS_ASSERT_EQ(12, dict->used);
  MS_ASSERT_EQ(15, dict->fill);
  MS_ASSERT_EQ(15, dict->entriesLen);

  const int expectedOrder[] = {1, 2, 3, 4, 6, 7, 9, 10, 11, 0, 5, 8};
  int64_t cursor = 0;
  for (size_t i = 0; i < sizeof(expectedOrder) / sizeof(expectedOrder[0]); ++i) {
    int index = expectedOrder[i];
    struct MsObject* key = NULL;
    struct MsObject* value = NULL;
    MS_ASSERT_TRUE(msDictNext(dict, &cursor, &key, &value));
    MS_ASSERT_TRUE(key == (struct MsObject*)keys[index]);
    MS_ASSERT_TRUE(value == values[index]);
  }
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  MS_ASSERT_TRUE(!msDictNext(dict, &cursor, &key, &value));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictProbeVisitsAllSlotsAndReinsertsAtEnd) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  struct MsString* firstKey = msStringFromCStr(&L->heap, "probe_first");
  struct MsString* secondKey = msStringFromCStr(&L->heap, "probe_second");
  firstKey->hash = 3;
  secondKey->hash = 3;
  struct MsObject* firstValue = msNewInt(L, 1);
  struct MsObject* secondValue = msNewInt(L, 2);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)firstKey, firstValue));
  msMemSetFailAfter(0);
  MsResult secondResult = msDictSetValue(L, dict, (struct MsObject*)secondKey, secondValue);
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_OK, secondResult);
  msStateClearError(L);
  MS_ASSERT_EQ(2, dict->used);
  MS_ASSERT_EQ(2, dict->entriesLen);
  MS_ASSERT_EQ(2, dict->fill);
  MS_ASSERT_EQ(7, dict->mask);
  MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)firstKey) == firstValue);
  MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)secondKey) == secondValue);

  MS_ASSERT_EQ(MS_OK, msDictDeleteKey(L, dict, (struct MsObject*)firstKey));
  MS_ASSERT_EQ(1, dict->used);
  MS_ASSERT_EQ(2, dict->fill);
  MS_ASSERT_TRUE(dict->entries[0].key == NULL);
  MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)firstKey) == NULL);
  MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)secondKey) == secondValue);
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));

  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)firstKey, firstValue));
  MS_ASSERT_EQ(2, dict->used);
  MS_ASSERT_EQ(3, dict->entriesLen);
  MS_ASSERT_EQ(3, dict->fill);
  MS_ASSERT_EQ(7, dict->mask);
  MS_ASSERT_TRUE(dict->entries[0].key == NULL);
  MS_ASSERT_TRUE(dict->entries[1].key == (struct MsObject*)secondKey);
  MS_ASSERT_TRUE(dict->entries[2].key == (struct MsObject*)firstKey);
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  MS_ASSERT_TRUE(msDictNext(dict, &cursor, &key, &value));
  MS_ASSERT_TRUE(key == (struct MsObject*)secondKey && value == secondValue);
  MS_ASSERT_TRUE(msDictNext(dict, &cursor, &key, &value));
  MS_ASSERT_TRUE(key == (struct MsObject*)firstKey && value == firstValue);
  MS_ASSERT_TRUE(!msDictNext(dict, &cursor, &key, &value));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictGrowthOomPreservesStorage) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  struct MsString* keys[7];
  struct MsObject* values[7];
  for (int i = 0; i < 7; ++i) {
    char name[16];
    snprintf(name, sizeof(name), "oom_%d", i);
    keys[i] = msStringFromCStr(&L->heap, name);
    values[i] = msNewInt(L, i);
    if (i < 6) {
      MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)keys[i], values[i]));
    }
  }
  for (int64_t failAfter = 0; failAfter < 2; ++failAfter) {
    struct MsDictEntry* oldEntries = dict->entries;
    int32_t* oldIndices = dict->indices;
    msMemSetFailAfter(failAfter);
    MsResult result = msDictSetValue(L, dict, (struct MsObject*)keys[6], values[6]);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(MS_ERROR_OOM, result);
    MS_ASSERT_TRUE(dict->entries == oldEntries);
    MS_ASSERT_TRUE(dict->indices == oldIndices);
    MS_ASSERT_EQ(6, dict->used);
    MS_ASSERT_EQ(6, dict->fill);
    MS_ASSERT_EQ(7, dict->mask);
    MS_ASSERT_TRUE(msDictGetValue(L, dict, (struct MsObject*)keys[0]) == values[0]);
    msStateClearError(L);
  }
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, (struct MsObject*)keys[6], values[6]));
  MS_ASSERT_EQ(7, dict->used);
  MS_ASSERT_EQ(15, dict->mask);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictEqualityPropagatesHashErrors) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* left = (struct MsDict*)msNewDict(L);
  struct MsDict* right = (struct MsDict*)msNewDict(L);
  struct MsObject* key = (struct MsObject*)msStringFromCStr(&L->heap, "key");
  struct MsObject* value = msNewInt(L, 42);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, left, key, value));
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, right, key, value));
  MS_ASSERT_TRUE(msDictEqual(L, left, right));
  MS_ASSERT_TRUE(msDictEqual(L, left, left));

  left->entries[0].key = msNewList(L, 0);
  MS_ASSERT_TRUE(!msDictEqual(L, left, right));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type: 'list'") != NULL);
  msStateClearError(L);
  left->entries[0].key = key;
  MS_ASSERT_TRUE(msDictEqual(L, left, right));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictSetAndRemovePropagateKeyComparisonErrors) {
  for (int operation = 0; operation < 2; ++operation) {
    msMemResetStats();
    MsState* L = msNewState();
    MS_ASSERT_TRUE(L != NULL);
    if (L == NULL) {
      return;
    }
    struct MsDict* dict = (struct MsDict*)msNewDict(L);
    struct MsObject* keys[6];
    for (int64_t i = 0; i < 6; ++i) {
      char name[16];
      snprintf(name, sizeof(name), "key_%lld", (long long)i);
      keys[i] = (struct MsObject*)msStringFromCStr(&L->heap, name);
      MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, keys[i], msNewInt(L, i)));
    }
    uint32_t hash = 0;
    MS_ASSERT_TRUE(msObjectHash(L, keys[0], &hash));
    struct MsDict* storedKey = (struct MsDict*)msNewDict(L);
    struct MsDict* queryKey = (struct MsDict*)msNewDict(L);
    struct MsObject* nestedKey = (struct MsObject*)msStringFromCStr(&L->heap, "nested");
    MS_ASSERT_EQ(MS_OK, msDictSetValue(L, storedKey, nestedKey, msNewInt(L, 1)));
    MS_ASSERT_EQ(MS_OK, msDictSetValue(L, queryKey, nestedKey, msNewInt(L, 1)));
    storedKey->entries[0].key = msNewList(L, 0);
    dict->entries[0].key = (struct MsObject*)storedKey;
    struct MsDictEntry* oldEntries = dict->entries;
    int32_t* oldIndices = dict->indices;

    MsResult result = operation == 0
        ? msDictSetValueHashed(L, dict, (struct MsObject*)queryKey, msNewInt(L, 9), hash)
        : msDictRemoveEntryHashed(L, dict, (struct MsObject*)queryKey, hash, true, NULL);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, result);
    MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
    MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type: 'list'") != NULL);
    MS_ASSERT_TRUE(dict->entries == oldEntries);
    MS_ASSERT_TRUE(dict->indices == oldIndices);
    MS_ASSERT_EQ(6, dict->used);
    MS_ASSERT_EQ(6, dict->fill);
    MS_ASSERT_EQ(6, dict->entriesLen);
    MS_ASSERT_EQ(7, dict->mask);
    msCloseState(L);
    struct MsMemStats stats;
    msMemGetStats(&stats);
    MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
  }
}

static struct MsString* msTestMethodQuery(const char* name) {
  size_t len = strlen(name);
  struct MsString* query = msAlloc(sizeof(*query) + len + 1);
  MS_ASSERT_TRUE(query != NULL);
  if (query == NULL) {
    return NULL;
  }
  query->byteLen = len;
  memcpy(query->data, name, len + 1);
  return query;
}

MS_TEST(object, dictSnapshotOomRestoresRootStack) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  struct MsObject* key = (struct MsObject*)msStringFromCStr(&L->heap, "key");
  struct MsObject* value = msNewInt(L, 42);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, key, value));
  struct MsString* itemsName = msStringFromCStr(&L->heap, "items");
  struct MsObject* itemsMethod = msDictMethod(L, itemsName, true);
  MS_ASSERT_TRUE(itemsMethod != NULL);
  MsCFunction items = msAsCFunction(itemsMethod);
  struct MsObject* argv[] = {(struct MsObject*)dict};
  for (int64_t failAfter = 0; failAfter <= 5; ++failAfter) {
    msMemSetFailAfter(failAfter);
    struct MsObject* snapshot = items(L, 1, argv);
    msMemSetFailAfter(-1);
    MS_ASSERT_EQ(0, L->gc.rootCount);
    if (failAfter < 5) {
      MS_ASSERT_TRUE(snapshot == NULL);
      MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
      msStateClearError(L);
    } else {
      MS_ASSERT_TRUE(snapshot != NULL);
      MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
      MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag(snapshot));
      struct MsList* result = (struct MsList*)snapshot;
      MS_ASSERT_EQ(1, msListLen(result));
      struct MsList* item = (struct MsList*)result->items[0];
      MS_ASSERT_EQ(MS_TYPE_LIST, msObjectTag((struct MsObject*)item));
      MS_ASSERT_EQ(2, msListLen(item));
      MS_ASSERT_TRUE(item->items[0] == key);
      MS_ASSERT_TRUE(item->items[1] == value);
    }
    msFree(L->gc.roots);
    L->gc.roots = NULL;
    L->gc.rootCapacity = 0;
  }
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictSnapshotNestedRootGrowthOomRestoresBaseline) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  struct MsObject* key = (struct MsObject*)msStringFromCStr(&L->heap, "key");
  struct MsObject* value = msNewInt(L, 42);
  MS_ASSERT_EQ(MS_OK, msDictSetValue(L, dict, key, value));
  struct MsString* itemsName = msStringFromCStr(&L->heap, "items");
  struct MsObject* itemsMethod = msDictMethod(L, itemsName, true);
  MS_ASSERT_TRUE(itemsMethod != NULL);
  MsCFunction items = msAsCFunction(itemsMethod);
  struct MsObject* argv[] = {(struct MsObject*)dict};

  MS_ASSERT_EQ(MS_OK, msVmRootPush(L, msNewNil(L)));
  while (L->gc.rootCount < L->gc.rootCapacity - 1) {
    MS_ASSERT_EQ(MS_OK, msVmRootPush(L, msNewNil(L)));
  }
  size_t baseline = L->gc.rootCount;
  size_t initialCapacity = L->gc.rootCapacity;
  struct MsObject** initialRoots = L->gc.roots;
  MS_ASSERT_EQ(initialCapacity - 1, baseline);

  msMemSetFailAfter(4);
  struct MsObject* snapshot = items(L, 1, argv);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(snapshot == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(baseline, L->gc.rootCount);
  MS_ASSERT_EQ(initialCapacity, L->gc.rootCapacity);
  MS_ASSERT_TRUE(L->gc.roots == initialRoots);
  msStateClearError(L);

  while (L->gc.rootCount > 0) {
    msVmRootPop(L);
  }
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, dictMethodCacheOomRetriesAndBoundMethod) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* dict = msNewDict(L);
  struct MsString* getName = msTestMethodQuery("get");
  struct MsString* popName = msStringFromCStr(&L->heap, "pop");
  MS_ASSERT_TRUE(dict != NULL && getName != NULL && popName != NULL);

  msMemSetFailAfter(0);
  struct MsObject* getMethod = msDictMethod(L, getName, true);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(getMethod == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(L->dictMethods[0] == NULL);
  msStateClearError(L);
  getMethod = msDictMethod(L, getName, true);
  MS_ASSERT_TRUE(getMethod != NULL);
  MS_ASSERT_TRUE(L->dictMethods[0] == getMethod);

  msMemSetFailAfter(0);
  struct MsObject* popMethod = msDictMethod(L, popName, true);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(popMethod == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(L->dictMethods[1] == NULL);
  msStateClearError(L);
  popMethod = msDictMethod(L, popName, true);
  MS_ASSERT_TRUE(popMethod != NULL);
  MS_ASSERT_TRUE(L->dictMethods[1] == popMethod);

  msMemSetFailAfter(0);
  struct MsObject* cached = msDictMethod(L, getName, true);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(cached == getMethod);
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));

  msMemSetFailAfter(0);
  struct MsObject* bound = msObjGetAttr(L, dict, getName);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(bound == NULL);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_TRUE(L->dictMethods[0] == getMethod);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msStateClearError(L);
  bound = msObjGetAttr(L, dict, getName);
  MS_ASSERT_TRUE(bound != NULL);
  MS_ASSERT_EQ(MS_TYPE_BOUND_METHOD, msObjectTag(bound));
  MS_ASSERT_TRUE(((struct MsBoundMethod*)bound)->receiver == dict);
  MS_ASSERT_TRUE(((struct MsBoundMethod*)bound)->callable == getMethod);
  MS_ASSERT_TRUE(L->dictMethods[0] == getMethod);

  msFree(getName);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, unhashableKeysSetErrors) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* key = msNewList(L, 0);
  struct MsObject* value = msNewInt(L, 2);
  struct MsDict* dict = (struct MsDict*)msNewDict(L);
  uint32_t hash = 0;
  MS_ASSERT_TRUE(!msObjectHash(L, key, &hash));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_EQ(0, strcmp(msStateErrorMessage(L), "TypeError: unhashable type: 'list'"));
  msStateClearError(L);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msDictSetValue(L, dict, key, value));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type") != NULL);
  msStateClearError(L);
  MS_ASSERT_TRUE(msDictGetValue(L, dict, key) == NULL);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type") != NULL);
  msStateClearError(L);
  MS_ASSERT_TRUE(!msDictContainsKey(L, dict, key));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type") != NULL);
  msStateClearError(L);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msDictDeleteKey(L, dict, key));
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "unhashable type") != NULL);
  msStateClearError(L);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, publicContainerApi) {
  MS_ASSERT_TRUE(msTestNewList(NULL, 0) == NULL);
  MS_ASSERT_TRUE(msTestNewDict(NULL) == NULL);
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MsObject* list = msTestNewList(L, 0);
  MsObject* value = msNewInt(L, 11);
  msListAppend(L, list, value);
  MS_ASSERT_EQ(1, msLen(L, list));
  MS_ASSERT_TRUE(msListGet(L, list, -1) == value);
  MsObject* replacement = msNewInt(L, 12);
  msListSet(L, list, 0, replacement);
  MS_ASSERT_TRUE(msListGet(L, list, 0) == replacement);
  MsObject* string = (MsObject*)msStringFromCStr(&L->heap, "abc");
  MsObject* dict = msTestNewDict(L);
  MS_ASSERT_EQ(3, msLen(L, string));
  MS_ASSERT_EQ(0, msLen(L, dict));
  MsObject* dictKey = (MsObject*)msStringFromCStr(&L->heap, "key");
  msDictSet(L, dict, dictKey, value);
  MS_ASSERT_EQ(1, msLen(L, dict));
  MS_ASSERT_TRUE(msDictGet(L, dict, dictKey) == value);
  MS_ASSERT_TRUE(msDictContains(L, dict, dictKey));
  msDictSet(L, dict, dictKey, replacement);
  MS_ASSERT_TRUE(msDictGet(L, dict, dictKey) == replacement);
  MS_ASSERT_EQ(1, msLen(L, dict));
  msDictDelete(L, dict, dictKey);
  MS_ASSERT_EQ(0, msLen(L, dict));
  MS_ASSERT_TRUE(!msDictContains(L, dict, dictKey));
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));
  MS_ASSERT_TRUE(msDictGet(L, dict, dictKey) == msNewNil(L));
  msDictDelete(L, dict, dictKey);
  MS_ASSERT_TRUE(strstr(msStateErrorMessage(L), "KeyError") != NULL);
  msStateClearError(L);

  MS_ASSERT_EQ(-1, msLen(L, value));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(msListGet(L, value, 0) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msListSet(L, list, 0, NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msListAppend(L, NULL, value);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(msDictGet(L, value, dictKey) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictSet(L, dict, dictKey, NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(!msDictContains(L, dict, NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictDelete(L, NULL, dictKey);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_EQ(-1, msLen(L, NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(msListGet(L, NULL, 0) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msListSet(L, value, 0, replacement);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msListAppend(L, value, replacement);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(msDictGet(L, dict, NULL) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictSet(L, value, dictKey, replacement);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictSet(L, dict, NULL, replacement);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(!msDictContains(L, value, dictKey));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictDelete(L, value, dictKey);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  msDictDelete(L, dict, NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_TRUE(msNewList(L, -1) == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);
  MS_ASSERT_EQ(-1, msLen(NULL, NULL));
  MS_ASSERT_TRUE(msListGet(NULL, NULL, 0) == NULL);
  msListSet(NULL, NULL, 0, NULL);
  msListAppend(NULL, NULL, NULL);
  MS_ASSERT_TRUE(msDictGet(NULL, NULL, NULL) == NULL);
  msDictSet(NULL, NULL, NULL, NULL);
  MS_ASSERT_TRUE(!msDictContains(NULL, NULL, NULL));
  msDictDelete(NULL, NULL, NULL);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static void msTestClassChildVisit(struct MsObject* child, void* context) {
  MS_ASSERT_TRUE(child != NULL);
  int* count = (int*)context;
  ++*count;
}

MS_TEST(object, classNameTableGrowthDeleteAndIdentityHash) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsNameTable table;
  msNameTableInit(&table);
  MS_ASSERT_TRUE(table.entries == NULL);
  MS_ASSERT_EQ(-1, table.mask);
  struct MsString* keys[12];
  for (int i = 0; i < 12; ++i) {
    char name[16];
    snprintf(name, sizeof(name), "field_%d", i);
    keys[i] = msStringFromCStr(&L->heap, name);
    MS_ASSERT_TRUE(keys[i] != NULL);
    MS_ASSERT_EQ(MS_OK, msNameTableSet(L, &table, keys[i], msNewInt(L, i)));
  }
  MS_ASSERT_EQ(12, table.used);
  MS_ASSERT_EQ(31, table.mask);
  for (int i = 0; i < 12; ++i) {
    MS_ASSERT_EQ(i, msIntWordValue(msNameTableGet(&table, keys[i])));
  }
  MS_ASSERT_TRUE(msNameTableDelete(&table, keys[2]));
  MS_ASSERT_TRUE(msNameTableDelete(&table, keys[5]));
  MS_ASSERT_TRUE(msNameTableDelete(&table, keys[8]));
  MS_ASSERT_TRUE(!msNameTableDelete(&table, keys[8]));
  MS_ASSERT_EQ(9, table.used);
  MS_ASSERT_EQ(12, table.fill);
  for (int i = 0; i < 12; ++i) {
    if (i == 2 || i == 5 || i == 8) {
      MS_ASSERT_EQ(MS_OK, msNameTableSet(L, &table, keys[i], msNewInt(L, 100 + i)));
    }
  }
  MS_ASSERT_EQ(12, table.used);
  MS_ASSERT_EQ(12, table.fill);
  MS_ASSERT_EQ(102, msIntWordValue(msNameTableGet(&table, keys[2])));
  MS_ASSERT_EQ(MS_OK, msNameTableSet(L, &table, keys[2], msNewInt(L, 202)));
  MS_ASSERT_EQ(202, msIntWordValue(msNameTableGet(&table, keys[2])));
  msNameTableDestroy(L, &table);
  MS_ASSERT_TRUE(table.entries == NULL);

  struct MsObject* klass = msNewClass(L, msStringFromCStr(&L->heap, "Identity"));
  struct MsObject* first = msNewInstance(L, (struct MsClass*)klass);
  struct MsObject* second = msNewInstance(L, (struct MsClass*)klass);
  MS_ASSERT_TRUE(klass != NULL && first != NULL && second != NULL);
  MS_ASSERT_EQ((long long)msTestObjectHash(L, first), (long long)msTestObjectHash(L, first));
  MS_ASSERT_EQ((long long)msTestObjectHash(L, klass), (long long)msTestObjectHash(L, klass));
  MS_ASSERT_TRUE(msObjectValueEquals(NULL, first, first));
  MS_ASSERT_TRUE(!msObjectValueEquals(NULL, first, second));
  const char* longName = "attribute-name-that-is-longer-than-the-intern-limit";
  msSetAttr(L, first, longName, msNewInt(L, 77));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  struct MsObject* attr = msGetAttr(L, first, longName);
  MS_ASSERT_TRUE(attr != NULL && msIntWordValue(attr) == 77);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_TRUE(msHasAttr(L, first, longName));
  msDelAttr(L, first, longName);
  MS_ASSERT_TRUE(!msHasAttr(L, first, longName));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msSetAttr(L, first, NULL, msNewInt(L, 0));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msStateClearError(L);
  msCoroutineDestroy(&L->main);
  msCoroutineInit(&L->main);
  msMemSetFailAfter(0);
  msSetAttr(L, first, longName, msNewInt(L, 0));
  msMemSetFailAfter(-1);
  MS_ASSERT_EQ(MS_ERROR_OOM, msStateErrorResult(L));
  MS_ASSERT_EQ(0, L->gc.rootCount);
  msStateClearError(L);
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(L, (struct MsClass*)klass,
      msStringFromCStr(&L->heap, "method-name-that-is-longer-than-the-intern-limit"), msNewInt(L, 1)));
  MS_ASSERT_EQ(MS_OK, msClassAddStatic(L, (struct MsClass*)klass, msStringFromCStr(&L->heap, "static"),
      msNewInt(L, 2)));
  MS_ASSERT_EQ(MS_OK, msObjSetAttr(L, first, msStringFromCStr(&L->heap, "field"), msNewInt(L, 3)));
  struct MsObject* bound = msNewBoundMethod(L, first, msNewInt(L, 4));
  int childCount = 0;
  msClassVisitChildren(L, klass, msTestClassChildVisit, &childCount);
  msClassVisitChildren(L, first, msTestClassChildVisit, &childCount);
  msClassVisitChildren(L, bound, msTestClassChildVisit, &childCount);
  MS_ASSERT_EQ(10, childCount);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, classMroVersionsAndHomeClass) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsClass* first = (struct MsClass*)msNewClass(L, msStringFromCStr(&L->heap, "First"));
  struct MsClass* second = (struct MsClass*)msNewClass(L, msStringFromCStr(&L->heap, "Second"));
  struct MsClass* third = (struct MsClass*)msNewClass(L, msStringFromCStr(&L->heap, "Third"));
  MS_ASSERT_EQ(MS_OK, msClassSetBase(L, second, &first->type));
  MS_ASSERT_EQ(MS_OK, msClassSetBase(L, third, &second->type));
  MS_ASSERT_TRUE(msClassIsSubclass((struct MsObject*)third, (struct MsObject*)first));
  MS_ASSERT_TRUE(msClassIsSubclass((struct MsObject*)third, (struct MsObject*)third));
  MS_ASSERT_TRUE(!msClassIsSubclass((struct MsObject*)first, (struct MsObject*)third));
  MS_ASSERT_EQ(1, first->subclassCount);
  MS_ASSERT_EQ(1, second->subclassCount);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msClassSetBase(L, third, &first->type));
  MS_ASSERT_TRUE(third->type.base == &second->type);
  MS_ASSERT_EQ(1, second->subclassCount);
  msStateClearError(L);

  struct MsProto* proto = msAlloc(sizeof(*proto));
  memset(proto, 0, sizeof(*proto));
  proto->header.tag = MS_TYPE_PROTO;
  proto->refcount = 1;
  struct MsObject* function = msNewFunction(L, proto);
  struct MsString* inheritedName = msStringFromCStr(&L->heap, "inherited");
  struct MsString* overriddenName = msStringFromCStr(&L->heap, "overridden");
  struct MsObject* override = msNewInt(L, 22);
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(L, first, inheritedName, function));
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(L, first, overriddenName, msNewInt(L, 11)));
  MS_ASSERT_EQ(MS_OK, msClassAddMethod(L, second, overriddenName, override));
  MS_ASSERT_TRUE(msClassFindMethod(third, inheritedName) == function);
  MS_ASSERT_TRUE(msClassFindMethod(third, overriddenName) == override);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->homeClass == first);

  uint32_t firstVersion = first->methodVersion;
  uint32_t secondVersion = second->methodVersion;
  uint32_t thirdVersion = third->methodVersion;
  MS_ASSERT_EQ(MS_OK, msClassAddStatic(L, first, msStringFromCStr(&L->heap, "static"), msNewInt(L, 1)));
  MS_ASSERT_EQ(firstVersion + 1, first->methodVersion);
  MS_ASSERT_EQ(secondVersion + 1, second->methodVersion);
  MS_ASSERT_EQ(thirdVersion + 1, third->methodVersion);
  MS_ASSERT_EQ(1, msIntWordValue(msClassFindStatic(third, msStringFromCStr(&L->heap, "static"))));

  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, (struct MsObject*)first));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_TRUE(msClassFindMethod(third, inheritedName) == function);
  MS_ASSERT_TRUE(((struct MsFunction*)function)->homeClass == first);
  msGcRootPop(L);
  msProtoFree(proto);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, exceptionHierarchyAndExtendedLayout) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsClass* valueError = msExceptionTypeOf(L, MS_EXC_VALUE_ERROR);
  struct MsClass* exception = msExceptionTypeOf(L, MS_EXC_EXCEPTION);
  struct MsClass* base = msExceptionTypeOf(L, MS_EXC_BASE_EXCEPTION);
  MS_ASSERT_TRUE(valueError != NULL && exception != NULL && base != NULL);
  MS_ASSERT_TRUE(msExceptionClassIsA(valueError, exception));
  MS_ASSERT_TRUE(msExceptionClassIsA(valueError, base));
  MS_ASSERT_TRUE(!msExceptionClassIsA(exception, valueError));
  struct MsObject* object = msExceptionNew(L, valueError, msHeapNil(&L->heap));
  MS_ASSERT_TRUE(object != NULL);
  MS_ASSERT_TRUE(msExceptionFromObject(L, object) == (struct MsException*)object);
  MS_ASSERT_EQ(MS_TYPE_INSTANCE, msObjectTag(object));
  MS_ASSERT_TRUE(msExceptionIsA(L, object, exception));
  MS_ASSERT_TRUE(msExceptionFromObject(L, msHeapNil(&L->heap)) == NULL);

  struct MsObject* ordinaryClass = msNewClass(L, msStringFromCStr(&L->heap, "Ordinary"));
  struct MsObject* ordinary = msNewInstance(L, (struct MsClass*)ordinaryClass);
  MS_ASSERT_TRUE(ordinary != NULL);
  MS_ASSERT_TRUE(msExceptionFromObject(L, ordinary) == NULL);
  MS_ASSERT_TRUE(!msExceptionIsA(L, ordinary, base));
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, rangeArithmeticAndNativeListIteration) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* rangeObject = msRangeNew(L, 0, 10, 3);
  MS_ASSERT_TRUE(rangeObject != NULL);
  MS_ASSERT_EQ(MS_TYPE_RANGE, msObjectTag(rangeObject));
  MS_ASSERT_EQ(4, msRangeLen((const struct MsRange*)rangeObject));
  struct MsObject* negative = msRangeNew(L, 5, 0, -2);
  MS_ASSERT_EQ(3, msRangeLen((const struct MsRange*)negative));
  struct MsObject* tooLarge = msRangeNew(L, INT64_MIN, INT64_MAX, 1);
  MS_ASSERT_TRUE(tooLarge == NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msStateErrorResult(L));
  msStateClearError(L);

  struct MsObject* edge = msRangeNew(L, INT64_MAX - 1, INT64_MAX, 2);
  struct MsObject* iterator = NULL;
  MS_ASSERT_EQ(MS_OK, msIterGetIter(L, edge, &iterator));
  MS_ASSERT_TRUE(iterator != NULL && iterator != edge);
  struct MsObject* value = NULL;
  bool hasValue = false;
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(hasValue && msIntWordValue(value) == INT64_MAX - 1);
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(!hasValue);
  MS_ASSERT_EQ(MS_OK, msStateErrorResult(L));

  struct MsObject* negativeEdge = msRangeNew(L, INT64_MIN + 1, INT64_MIN, -2);
  MS_ASSERT_EQ(MS_OK, msIterGetIter(L, negativeEdge, &iterator));
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(hasValue && msIntWordValue(value) == INT64_MIN + 1);
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(!hasValue);

  struct MsObject* list = msNewList(L, 0);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, msNewInt(L, 7)));
  MS_ASSERT_EQ(MS_OK, msIterGetIter(L, list, &iterator));
  MS_ASSERT_EQ(MS_OK, msGcRootPush(L, iterator));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)list, msNewInt(L, 8)));
  MS_ASSERT_EQ(MS_OK, msGcCollect(L));
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(hasValue && msIntWordValue(value) == 7);
  MS_ASSERT_EQ(MS_OK, msIterNext(L, iterator, &value, &hasValue));
  MS_ASSERT_TRUE(hasValue && msIntWordValue(value) == 8);
  msGcRootPop(L);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(object, bigIntAllocationFailuresDoNotLeak) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* a = msNewIntFromString(L, "1267650600228229401496703205376", 10);
  MS_ASSERT_TRUE(a != NULL && msGcRootPush(L, a) == MS_OK);
  struct MsObject* b = msNewInt(L, 3);
  MS_ASSERT_TRUE(b != NULL && msGcRootPush(L, b) == MS_OK);
  struct MsObject* (*const operations[])(MsState*, struct MsObject*, struct MsObject*) = {
    msIntAdd, msIntMul, msIntFloorDiv, msIntMod, msIntPow, msIntBitAnd, msIntShl,
  };
  for (size_t i = 0; i < MS_ARRAY_LEN(operations); ++i) {
    for (int64_t failAfter = 0; failAfter < 8; ++failAfter) {
      msStateClearError(L);
      msMemSetFailAfter(failAfter);
      struct MsObject* result = operations[i](L, a, b);
      msMemSetFailAfter(-1);
      if (result == NULL) {
        MS_ASSERT_TRUE(msStateErrorResult(L) != MS_OK);
      }
    }
  }
  msMemSetFailAfter(-1);
  msStateClearError(L);
  msGcRootPop(L);
  msGcRootPop(L);
  msCloseState(L);
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

static const MsTestCase msTestCases[] = {
  {"object.typeTagCountIs21", testobjecttypeTagCountIs21},
  {"object.typeTagNamesCompleteDistinctOrdered", testobjecttypeTagNamesCompleteDistinctOrdered},
  {"object.internalProtoTagIsOutsideHeapTypes", testobjectinternalProtoTagIsOutsideHeapTypes},
  {"object.allocLinksIntoAllObjectsList", testobjectallocLinksIntoAllObjectsList},
  {"object.freeUnlinksHeadMidTail", testobjectfreeUnlinksHeadMidTail},
  {"object.freeUnlinkedObjectIsIgnored", testobjectfreeUnlinkedObjectIsIgnored},
  {"object.allocOomReturnsNull", testobjectallocOomReturnsNull},
  {"object.heapDestroyNullAndZeroedSafe", testobjectheapDestroyNullAndZeroedSafe},
  {"object.allocMinimumSizeIsBaseObject", testobjectallocMinimumSizeIsBaseObject},
  {"object.heapInitDestroyNoLeaks", testobjectheapInitDestroyNoLeaks},
  {"object.heapInitOomLeavesHeapZeroed", testobjectheapInitOomLeavesHeapZeroed},
  {"object.typeObjectsCompleteAndSelfReferential", testobjecttypeObjectsCompleteAndSelfReferential},
  {"object.permanentObjectsNotLinked", testobjectpermanentObjectsNotLinked},
  {"object.singletonAccessorsIdentity", testobjectsingletonAccessorsIdentity},
  {"object.intCacheIdentityAtBoundaries", testobjectintCacheIdentityAtBoundaries},
  {"object.intUncachedAllocates", testobjectintUncachedAllocates},
  {"object.intAccessorsRoundtrip", testobjectintAccessorsRoundtrip},
  {"object.intNewOomReturnsNull", testobjectintNewOomReturnsNull},
  {"object.floatRoundtripPreservesBits", testobjectfloatRoundtripPreservesBits},
  {"object.boolValueAccessor", testobjectboolValueAccessor},
  {"object.floatNewOomReturnsNull", testobjectfloatNewOomReturnsNull},
  {"object.valueEqualsScalars", testobjectvalueEqualsScalars},
  {"object.valueEqualsNaNAndIdentity", testobjectvalueEqualsNaNAndIdentity},
  {"object.valueEqualsStringAndCrossTag", testobjectvalueEqualsStringAndCrossTag},
  {"object.hashConsistentWithEquals", testobjecthashConsistentWithEquals},
  {"object.valueEqualsLargeIntPrecision", testobjectvalueEqualsLargeIntPrecision},
  {"object.truthinessTable", testobjecttruthinessTable},
  {"object.listNormalizeIndexAndMutation", testobjectlistNormalizeIndexAndMutation},
  {"object.listInsertAndRemoveOomPreserveItems", testobjectlistInsertAndRemoveOomPreserveItems},
  {"object.dictHashStorageGrowthReinsertionAndIteration", testobjectdictHashStorageGrowthReinsertionAndIteration},
  {"object.dictProbeVisitsAllSlotsAndReinsertsAtEnd", testobjectdictProbeVisitsAllSlotsAndReinsertsAtEnd},
  {"object.dictGrowthOomPreservesStorage", testobjectdictGrowthOomPreservesStorage},
  {"object.dictEqualityPropagatesHashErrors", testobjectdictEqualityPropagatesHashErrors},
  {"object.dictSetAndRemovePropagateKeyComparisonErrors", testobjectdictSetAndRemovePropagateKeyComparisonErrors},
  {"object.dictSnapshotOomRestoresRootStack", testobjectdictSnapshotOomRestoresRootStack},
  {"object.dictSnapshotNestedRootGrowthOomRestoresBaseline",
      testobjectdictSnapshotNestedRootGrowthOomRestoresBaseline},
  {"object.dictMethodCacheOomRetriesAndBoundMethod", testobjectdictMethodCacheOomRetriesAndBoundMethod},
  {"object.unhashableKeysSetErrors", testobjectunhashableKeysSetErrors},
  {"object.publicContainerApi", testobjectpublicContainerApi},
  {"object.classNameTableGrowthDeleteAndIdentityHash", testobjectclassNameTableGrowthDeleteAndIdentityHash},
  {"object.classMroVersionsAndHomeClass", testobjectclassMroVersionsAndHomeClass},
  {"object.exceptionHierarchyAndExtendedLayout", testobjectexceptionHierarchyAndExtendedLayout},
  {"object.rangeArithmeticAndNativeListIteration", testobjectrangeArithmeticAndNativeListIteration},
  {"object.bigIntAllocationFailuresDoNotLeak", testobjectbigIntAllocationFailuresDoNotLeak},
};

MS_TEST_MAIN(msTestCases)
