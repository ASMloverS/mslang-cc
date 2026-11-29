#include "module/ms_module.h"

#include <mslang/error.h>
#include <mslang/gc.h>
#include <mslang/module.h>
#include <mslang/state.h>

#include "core/ms_memory.h"
#include "object/ms_dict.h"
#include "object/ms_module.h"
#include "object/ms_string.h"
#include "platform/ms_path.h"
#include "vm/ms_state_internal.h"
#include "ms_test.h"

static const MsMethodDef msTestMethods[] = {
    {NULL, NULL, NULL},
};

MS_TEST(Module, NativeMetadataAndRegistryAliases) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  const MsModuleDef def = {
      .name = "registry_test",
      .doc = "registry test",
      .methods = msTestMethods,
  };
  MS_ASSERT_EQ(MS_OK, msRegisterModule(L, &def));
  MsObject* module = msModuleRegistryFind(L, "registry_test");
  MS_ASSERT_TRUE(module != NULL);
  MS_ASSERT_TRUE(module == msModulesLookupByName(L, "registry_test"));
  if (module != NULL) {
    struct MsModule* internal = (struct MsModule*)module;
    MsObject* file = msDictGetValue(L, internal->attrs,
        (MsObject*)msStringFromCStr(&L->heap, "__file__"));
    MS_ASSERT_TRUE(file != NULL);
    MS_ASSERT_EQ(MS_TYPE_NIL, msObjectTag(file));
  }
  MS_ASSERT_EQ(MS_OK, msModuleRegistryAdd(L, "registry_alias", module));
  MS_ASSERT_TRUE(msModuleRegistryFind(L, "registry_alias") == module);
  msGCCollect(L);
  MS_ASSERT_TRUE(msModuleRegistryFind(L, "registry_test") == module);
  msModuleRegistryRemove(L, "registry_alias");
  MS_ASSERT_TRUE(msModuleRegistryFind(L, "registry_alias") == NULL);
  MS_ASSERT_TRUE(msModuleRegistryFind(L, "registry_test") == module);
  msCloseState(L);
}

MS_TEST(Module, RegistryRejectsDifferentModuleUnderSameKey) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  const MsModuleDef firstDef = {
      .name = "registry_first",
      .methods = msTestMethods,
  };
  const MsModuleDef secondDef = {
      .name = "registry_second",
      .methods = msTestMethods,
  };
  MS_ASSERT_EQ(MS_OK, msRegisterModule(L, &firstDef));
  MsObject* first = msModuleRegistryFind(L, "registry_first");
  MsObject* second = msModuleNew(L, &secondDef);
  MS_ASSERT_TRUE(second != NULL);
  msRootPush(L, second);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msModuleRegistryAdd(L, "registry_first", second));
  MS_ASSERT_TRUE(msModuleRegistryFind(L, "registry_first") == first);
  msErrorClear(L);
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(Module, SyntaxFailureIsNotCached) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  char* testDir = msPathDirName(__FILE__);
  MS_ASSERT_TRUE(testDir != NULL);
  char* fixturePath = msPathJoin(testDir, "../fixtures/modules");
  MS_ASSERT_TRUE(fixturePath != NULL);
  char* importerDir = msPathNormalize(fixturePath);
  MS_ASSERT_TRUE(importerDir != NULL);
  msFree(fixturePath);
  msFree(testDir);
  for (int attempt = 0; attempt < 2; ++attempt) {
    MsObject* module = NULL;
    MS_ASSERT_EQ(MS_ERROR_SYNTAX, msModulesImportPathFrom(L, "./bad/syntax_err", importerDir, &module));
    MS_ASSERT_TRUE(module == NULL);
    MS_ASSERT_TRUE(msModulesLookupByName(L, "./bad/syntax_err") == NULL);
    msErrorClear(L);
  }
  msFree(importerDir);
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
    {"Module.NativeMetadataAndRegistryAliases", testModuleNativeMetadataAndRegistryAliases},
    {"Module.RegistryRejectsDifferentModuleUnderSameKey", testModuleRegistryRejectsDifferentModuleUnderSameKey},
    {"Module.SyntaxFailureIsNotCached", testModuleSyntaxFailureIsNotCached},
};

MS_TEST_MAIN(msTestCases)
