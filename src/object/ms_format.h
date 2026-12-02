#ifndef MSLANG_SRC_OBJECT_MS_FORMAT_H_
#define MSLANG_SRC_OBJECT_MS_FORMAT_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_str_op.h"

struct MsFormatSpec {
  uint32_t fill;
  char align;
  char sign;
  bool alternate;
  bool zeroPad;
  int64_t width;
  int64_t precision;
  char type;
};

void msFormatSpecInit(struct MsFormatSpec* spec);
MsResult msFormatParsePySpec(const char* spec, size_t specLen,
    struct MsFormatSpec* out, size_t* errAt);
MsResult msFormatValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec, struct MsStrBuf* out);
MsResult msFormatGo(MsState* L, const char* fmt, size_t fmtLen,
    int64_t argc, MsObject** args, struct MsStrBuf* out);

#endif  // MSLANG_SRC_OBJECT_MS_FORMAT_H_
