#ifndef MSLANG_SRC_PLATFORM_MS_PATH_H_
#define MSLANG_SRC_PLATFORM_MS_PATH_H_

#include <stdbool.h>

char msPathListSeparator(void);
bool msPathIsAbsolute(const char* path);
bool msPathIsFile(const char* path);
char* msPathJoin(const char* dir, const char* name);
char* msPathDirName(const char* path);
char* msPathNormalize(const char* path);
char* msPathExeDir(void);

#endif  // MSLANG_SRC_PLATFORM_MS_PATH_H_
