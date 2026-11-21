#include <string.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "ms_test.h"
#include "object/ms_list.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

MS_TEST(gc, initAndRegisterObjects) {
  msMemResetStats();
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsGcStats before;
  msGcGetStats(L, &before);
  MS_ASSERT_EQ(MS_GC_DEFAULT_THRESHOLD_BYTES, before.thresholdBytes);
  MS_ASSERT_EQ(0, before.collectCount);
  MS_ASSERT_EQ(0, L->gc.rootCount);
  MS_ASSERT_EQ(0, L->gc.markStackCount);
  struct MsObject* first = msNewInt(L, 5000);
  struct MsObject* second = msNewInt(L, 5001);
  MS_ASSERT_TRUE(first != NULL && second != NULL);
  MS_ASSERT_TRUE(L->gc.allObjects == second);
  MS_ASSERT_TRUE(second->header.gcNext == first);
  MS_ASSERT_EQ(MS_GC_WHITE, first->header.markColor);
  struct MsGcStats after;
  msGcGetStats(L, &after);
  MS_ASSERT_EQ(before.objectCount + 2, after.objectCount);
  MS_ASSERT_EQ(before.allocBytes + 2 * sizeof(struct MsInt), after.allocBytes);
  msCloseState(L);
  struct MsMemStats memory;
  msMemGetStats(&memory);
  MS_ASSERT_EQ(0, memory.liveBlocks);
}

MS_TEST(gc, marksNestedGraphWithBudget) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* outer = msNewList(L, 0);
  struct MsObject* inner = msNewList(L, 0);
  char bytes[41];
  memset(bytes, 'x', 40);
  bytes[40] = '\0';
  struct MsObject* string = (struct MsObject*)msStringNew(&L->heap, bytes, 40);
  MS_ASSERT_TRUE(outer != NULL && inner != NULL && string != NULL);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)outer, inner));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)inner, string));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
  MS_ASSERT_EQ(MS_GC_BLACK, outer->header.markColor);
  bool done = false;
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(!done);
  MS_ASSERT_EQ(MS_GC_BLACK, inner->header.markColor);
  MS_ASSERT_EQ(MS_GC_WHITE, string->header.markColor);
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(!done);
  MS_ASSERT_EQ(MS_GC_BLACK, string->header.markColor);
  MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
  MS_ASSERT_TRUE(done);
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, outer));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, NULL));
  msCloseState(L);
}

MS_TEST(gc, cyclicGraphMarkingTerminates) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  struct MsObject* first = msNewList(L, 0);
  struct MsObject* second = msNewList(L, 0);
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)first, second));
  MS_ASSERT_EQ(MS_OK, msListAppendValue(L, (struct MsList*)second, first));
  MS_ASSERT_EQ(MS_OK, msGcMarkObject(&L->gc, first));
  bool done = false;
  int steps = 0;
  while (!done && steps < 4) {
    MS_ASSERT_EQ(MS_OK, msGcMarkStep(L, 1, &done));
    ++steps;
  }
  MS_ASSERT_TRUE(done);
  MS_ASSERT_EQ(2, steps);
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
  {"gc.initAndRegisterObjects", testgcinitAndRegisterObjects},
  {"gc.marksNestedGraphWithBudget", testgcmarksNestedGraphWithBudget},
  {"gc.cyclicGraphMarkingTerminates", testgccyclicGraphMarkingTerminates},
};

MS_TEST_MAIN(msTestCases)
