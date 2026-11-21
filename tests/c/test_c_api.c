#include <string.h>

#include <mslang/mslang.h>

#include "ms_test.h"

MS_TEST(cApi, publicSurfaceAndLifecycle) {
  MS_ASSERT_EQ(0, MS_TYPE_NIL);
  MS_ASSERT_EQ(4, MS_TYPE_STR);
  MS_ASSERT_EQ(0, MS_VERSION_MAJOR);
  MS_ASSERT_EQ(1, MS_VERSION_MINOR);
  MS_ASSERT_EQ(0, MS_VERSION_PATCH);
  MS_ASSERT_TRUE(strcmp(msVersionString(), "0.1.0") == 0);

  msCloseState(NULL);
  MsState* L = msNewStateWithConfig(NULL);
  MS_ASSERT_TRUE(L != NULL);
  msCloseState(L);
}

MS_TEST(cApi, evalAndGlobals) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalStringAs(
    L, "answer := 40\nassert(answer == 40)\nfunc addTwo(v) {\n    return v + 2\n}\n", "globals.ms"));
  MS_ASSERT_TRUE(msGetGlobal(L, "answer") != NULL);
  MS_ASSERT_TRUE(msGetGlobal(L, "missing") == msNewNil(L));
  MsObject* value = msNewInt(L, 7);
  msRootPush(L, value);
  msSetGlobal(L, "answer", value);
  msRootPop(L);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(addTwo(answer) == 9)"));
  MsConfig config = {.gcThresholdBytes = 4096};
  MsState* configured = msNewStateWithConfig(&config);
  MS_ASSERT_TRUE(configured != NULL);
  msCloseState(configured);
  msCloseState(L);
}

MS_TEST(cApi, syntaxAndRuntimeResults) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, msEvalStringAs(L, "func broken(\n", "broken.ms"));
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL && strstr(message, "broken.ms") != NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(L, "assert(false)\n"));
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(true)\n"));
  msCloseState(L);
}

MS_TEST(cApi, nullArguments) {
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(NULL, ""));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(NULL, "", "null.ms"));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalFile(NULL, "null.ms"));

  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(L, NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, NULL, "null.ms"));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "", NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalFile(L, NULL));
  MS_ASSERT_TRUE(msGetGlobal(NULL, "name") == NULL);
  MS_ASSERT_TRUE(msGetGlobal(L, NULL) == NULL);
  msSetGlobal(L, NULL, msNewNil(L));
  msSetGlobal(L, "name", NULL);
  msRootPush(NULL, NULL);
  msRootPop(NULL);
  msGCDisable(NULL);
  msGCEnable(NULL);
  msGCCollect(NULL);
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
  {"cApi.publicSurfaceAndLifecycle", testcApipublicSurfaceAndLifecycle},
  {"cApi.evalAndGlobals", testcApievalAndGlobals},
  {"cApi.syntaxAndRuntimeResults", testcApisyntaxAndRuntimeResults},
  {"cApi.nullArguments", testcApinullArguments},
};

MS_TEST_MAIN(msTestCases)
