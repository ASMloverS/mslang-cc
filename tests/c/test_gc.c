#include <string.h>

#include "core/ms_memory.h"
#include "gc/ms_gc.h"
#include "ms_test.h"
#include "object/ms_object.h"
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

static const MsTestCase msTestCases[] = {
  {"gc.initAndRegisterObjects", testgcinitAndRegisterObjects},
};

MS_TEST_MAIN(msTestCases)
