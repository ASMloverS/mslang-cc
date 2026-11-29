#include "platform/ms_path.h"

#include <string.h>

#include "core/ms_memory.h"
#include "ms_test.h"

static int pathEndsWith(const char* path, const char* suffix) {
  size_t pathLen = strlen(path);
  size_t suffixLen = strlen(suffix);
  return pathLen >= suffixLen && strcmp(path + pathLen - suffixLen, suffix) == 0;
}

MS_TEST(Path, NormalizeFoldsDotsAndSeparators) {
  char* path = msPathNormalize("a/./b/../c");
  MS_ASSERT_TRUE(path != NULL);
  if (path != NULL) {
    MS_ASSERT_TRUE(msPathIsAbsolute(path));
    MS_ASSERT_TRUE(pathEndsWith(path, "/a/c"));
    MS_ASSERT_TRUE(strchr(path, '\\') == NULL);
  }
  msFree(path);
}

MS_TEST(Path, JoinAndDirName) {
  char* joined = msPathJoin("a/b", "c/../d.ms");
  MS_ASSERT_TRUE(joined != NULL);
  if (joined != NULL) {
    MS_ASSERT_TRUE(strcmp(joined, "a/b/c/../d.ms") == 0);
  }
  char* dir = msPathDirName(joined);
  MS_ASSERT_TRUE(dir != NULL);
  if (dir != NULL) {
    MS_ASSERT_TRUE(strcmp(dir, "a/b/c/..") == 0);
  }
  msFree(dir);
  msFree(joined);
}

MS_TEST(Path, DetectsReadableSourceFile) {
  MS_ASSERT_TRUE(msPathIsFile(__FILE__));
  MS_ASSERT_TRUE(!msPathIsFile("path-that-does-not-exist.ms"));
}

MS_TEST(Path, LocatesExecutableDirectory) {
  char* dir = msPathExeDir();
  MS_ASSERT_TRUE(dir != NULL);
  if (dir != NULL) {
    MS_ASSERT_TRUE(msPathIsAbsolute(dir));
    MS_ASSERT_TRUE(strchr(dir, '\\') == NULL);
  }
  msFree(dir);
}

MS_TEST(Path, RejectsInvalidInputWithoutLeaking) {
  struct MsMemStats before;
  struct MsMemStats after;
  msMemGetStats(&before);
  MS_ASSERT_TRUE(msPathNormalize(NULL) == NULL);
  MS_ASSERT_TRUE(msPathNormalize("") == NULL);
  MS_ASSERT_TRUE(msPathJoin(NULL, "x") == NULL);
  MS_ASSERT_TRUE(msPathDirName(NULL) == NULL);
  msMemGetStats(&after);
  MS_ASSERT_EQ(before.liveBlocks, after.liveBlocks);
}

static const MsTestCase msTestCases[] = {
    {"Path.NormalizeFoldsDotsAndSeparators", testPathNormalizeFoldsDotsAndSeparators},
    {"Path.JoinAndDirName", testPathJoinAndDirName},
    {"Path.DetectsReadableSourceFile", testPathDetectsReadableSourceFile},
    {"Path.LocatesExecutableDirectory", testPathLocatesExecutableDirectory},
    {"Path.RejectsInvalidInputWithoutLeaking", testPathRejectsInvalidInputWithoutLeaking},
};

MS_TEST_MAIN(msTestCases)
