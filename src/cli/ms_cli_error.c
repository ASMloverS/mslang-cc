#include "cli/ms_cli_error.h"

#include <stdio.h>

#include <mslang/error.h>

#include "object/ms_exception.h"
#include "object/ms_string.h"

int msCliReportError(MsState* L, MsResult result, bool recover) {
  struct MsObject* error = msErrorGet(L);
  int exitCode = 1;
  if (msExceptionSystemExitCode(L, error, stderr, &exitCode)) {
    return exitCode;
  }
  if (msExceptionFromObject(L, error) != NULL) {
    msExceptionPrintUncaught(L, error, stderr);
  } else if (error != NULL && msObjectTag(error) == MS_TYPE_STRING) {
    fprintf(stderr, "%s\n", msStringData((struct MsString*)error));
  } else {
    fputs("mslang: evaluation failed\n", stderr);
  }
  if (recover) {
    return -1;
  }
  switch (result) {
    case MS_ERROR_SYNTAX:
      return 2;
    case MS_ERROR_OOM:
      return 3;
    case MS_ERROR_RUNTIME:
      return 1;
    case MS_OK:
      return 0;
    default:
      return 1;
  }
}
