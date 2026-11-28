#ifndef MSLANG_SRC_CLI_MS_CLI_ERROR_H_
#define MSLANG_SRC_CLI_MS_CLI_ERROR_H_

#include <stdbool.h>

#include <mslang/error.h>
#include <mslang/state.h>

int msCliReportError(MsState* L, MsResult result, bool recover);

#endif  // MSLANG_SRC_CLI_MS_CLI_ERROR_H_
