#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "platform/ms_terminal.h"

#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif

bool msPlatformIsTerminal(FILE* file) {
  if (file == NULL) {
    return false;
  }
#if defined(_WIN32)
  return _isatty(_fileno(file)) != 0;
#else
  return isatty(fileno(file)) != 0;
#endif
}
