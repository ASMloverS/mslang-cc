#include "platform/ms_path.h"

#include <ctype.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#include <io.h>
#include <windows.h>
#else
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#endif

#include "core/ms_memory.h"

static bool pathIsSeparator(char ch) {
  return ch == '/' || ch == '\\';
}

static char* pathDuplicate(const char* text) {
  size_t len = strlen(text);
  char* copy = msAlloc(len + 1);
  if (copy != NULL) {
    memcpy(copy, text, len + 1);
  }
  return copy;
}

static void pathUseForwardSlashes(char* path) {
  for (size_t i = 0; path[i] != '\0'; ++i) {
    if (path[i] == '\\') {
      path[i] = '/';
    }
  }
}

char msPathListSeparator(void) {
#if defined(_WIN32)
  return ';';
#else
  return ':';
#endif
}

bool msPathIsAbsolute(const char* path) {
  if (path == NULL || path[0] == '\0') {
    return false;
  }
#if defined(_WIN32)
  return pathIsSeparator(path[0])
      || (isalpha((unsigned char)path[0]) && path[1] == ':' && pathIsSeparator(path[2]));
#else
  return path[0] == '/';
#endif
}

bool msPathIsFile(const char* path) {
  if (path == NULL || path[0] == '\0') {
    return false;
  }
#if defined(_WIN32)
  DWORD attributes = GetFileAttributesA(path);
  return attributes != INVALID_FILE_ATTRIBUTES
      && (attributes & FILE_ATTRIBUTE_DIRECTORY) == 0
      && _access(path, 4) == 0;
#else
  struct stat info;
  return stat(path, &info) == 0 && S_ISREG(info.st_mode) && access(path, R_OK) == 0;
#endif
}

char* msPathJoin(const char* dir, const char* name) {
  if (dir == NULL || name == NULL || name[0] == '\0') {
    return NULL;
  }
  size_t dirLen = strlen(dir);
  size_t nameLen = strlen(name);
  bool separator = dirLen > 0 && !pathIsSeparator(dir[dirLen - 1]);
  if (dirLen > SIZE_MAX - nameLen - (separator ? 2u : 1u)) {
    return NULL;
  }
  size_t total = dirLen + nameLen + (separator ? 1u : 0u);
  char* joined = msAlloc(total + 1);
  if (joined == NULL) {
    return NULL;
  }
  memcpy(joined, dir, dirLen);
  size_t offset = dirLen;
  if (separator) {
    joined[offset++] = '/';
  }
  memcpy(joined + offset, name, nameLen + 1);
  return joined;
}

char* msPathDirName(const char* path) {
  if (path == NULL || path[0] == '\0') {
    return NULL;
  }
  char* copy = pathDuplicate(path);
  if (copy == NULL) {
    return NULL;
  }
  pathUseForwardSlashes(copy);
  size_t len = strlen(copy);
  while (len > 1 && copy[len - 1] == '/' && !(len == 3 && copy[1] == ':')) {
    copy[--len] = '\0';
  }
  char* slash = strrchr(copy, '/');
  if (slash == NULL) {
    memcpy(copy, ".", 2);
    return copy;
  }
  if (slash == copy) {
    copy[1] = '\0';
    return copy;
  }
  if (slash == copy + 2 && copy[1] == ':') {
    copy[3] = '\0';
    return copy;
  }
  *slash = '\0';
  return copy;
}

static char* pathAbsolute(const char* path) {
#if defined(_WIN32)
  DWORD required = GetFullPathNameA(path, 0, NULL, NULL);
  if (required == 0) {
    return NULL;
  }
  char* absolute = msAlloc((size_t)required);
  if (absolute == NULL) {
    return NULL;
  }
  DWORD written = GetFullPathNameA(path, required, absolute, NULL);
  if (written == 0 || written >= required) {
    msFree(absolute);
    return NULL;
  }
  return absolute;
#else
  if (msPathIsAbsolute(path)) {
    return pathDuplicate(path);
  }
  size_t capacity = 256;
  char* cwd = NULL;
  for (;;) {
    char* grown = msRealloc(cwd, capacity);
    if (grown == NULL) {
      msFree(cwd);
      return NULL;
    }
    cwd = grown;
    if (getcwd(cwd, capacity) != NULL) {
      break;
    }
    if (errno != ERANGE || capacity > SIZE_MAX / 2) {
      msFree(cwd);
      return NULL;
    }
    capacity *= 2;
  }
  char* absolute = msPathJoin(cwd, path);
  msFree(cwd);
  return absolute;
#endif
}

static char* pathNormalizeAbsolute(const char* absolute) {
  size_t inputLen = strlen(absolute);
  char* output = msAlloc(inputLen + 2);
  if (output == NULL) {
    return NULL;
  }
  size_t inputPos = 0;
  size_t outputLen = 0;
  size_t rootLen = 0;
#if defined(_WIN32)
  if (isalpha((unsigned char)absolute[0]) && absolute[1] == ':') {
    output[outputLen++] = absolute[0];
    output[outputLen++] = ':';
    output[outputLen++] = '/';
    inputPos = 2;
    rootLen = 3;
  } else {
    output[outputLen++] = '/';
    rootLen = 1;
  }
#else
  output[outputLen++] = '/';
  rootLen = 1;
#endif
  while (absolute[inputPos] != '\0') {
    while (pathIsSeparator(absolute[inputPos])) {
      ++inputPos;
    }
    size_t start = inputPos;
    while (absolute[inputPos] != '\0' && !pathIsSeparator(absolute[inputPos])) {
      ++inputPos;
    }
    size_t segmentLen = inputPos - start;
    if (segmentLen == 0 || (segmentLen == 1 && absolute[start] == '.')) {
      continue;
    }
    if (segmentLen == 2 && absolute[start] == '.' && absolute[start + 1] == '.') {
      if (outputLen > rootLen) {
        while (outputLen > rootLen && output[outputLen - 1] != '/') {
          --outputLen;
        }
        if (outputLen > rootLen && output[outputLen - 1] == '/') {
          --outputLen;
        }
      }
      continue;
    }
    if (outputLen > rootLen) {
      output[outputLen++] = '/';
    }
    memcpy(output + outputLen, absolute + start, segmentLen);
    outputLen += segmentLen;
  }
  output[outputLen] = '\0';
  pathUseForwardSlashes(output);
#if defined(_WIN32)
  for (size_t i = 0; output[i] != '\0'; ++i) {
    output[i] = (char)tolower((unsigned char)output[i]);
  }
#endif
  return output;
}

char* msPathNormalize(const char* path) {
  if (path == NULL || path[0] == '\0') {
    return NULL;
  }
  char* absolute = pathAbsolute(path);
  if (absolute == NULL) {
    return NULL;
  }
  char* normalized = pathNormalizeAbsolute(absolute);
  msFree(absolute);
  return normalized;
}

#if !defined(_WIN32) && !defined(__APPLE__)
static char* pathLinuxExecutable(void) {
  size_t capacity = 256;
  char* path = NULL;
  for (;;) {
    char* grown = msRealloc(path, capacity);
    if (grown == NULL) {
      msFree(path);
      return NULL;
    }
    path = grown;
    ssize_t written = readlink("/proc/self/exe", path, capacity - 1);
    if (written < 0) {
      msFree(path);
      return NULL;
    }
    if ((size_t)written < capacity - 1) {
      path[written] = '\0';
      return path;
    }
    if (capacity > SIZE_MAX / 2) {
      msFree(path);
      return NULL;
    }
    capacity *= 2;
  }
}
#endif

char* msPathExeDir(void) {
  char* executable = NULL;
#if defined(_WIN32)
  size_t capacity = 256;
  for (;;) {
    char* grown = msRealloc(executable, capacity);
    if (grown == NULL) {
      msFree(executable);
      return NULL;
    }
    executable = grown;
    DWORD written = GetModuleFileNameA(NULL, executable, (DWORD)capacity);
    if (written == 0) {
      msFree(executable);
      return NULL;
    }
    if (written < capacity - 1) {
      executable[written] = '\0';
      break;
    }
    if (capacity > 32768) {
      msFree(executable);
      return NULL;
    }
    capacity *= 2;
  }
#elif defined(__APPLE__)
  uint32_t capacity = 0;
  (void)_NSGetExecutablePath(NULL, &capacity);
  if (capacity == 0) {
    return NULL;
  }
  executable = msAlloc((size_t)capacity);
  if (executable == NULL || _NSGetExecutablePath(executable, &capacity) != 0) {
    msFree(executable);
    return NULL;
  }
#else
  executable = pathLinuxExecutable();
#endif
  if (executable == NULL) {
    return NULL;
  }
  char* dir = msPathDirName(executable);
  msFree(executable);
  return dir;
}
