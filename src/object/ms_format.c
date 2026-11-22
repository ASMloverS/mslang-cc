#include "object/ms_format.h"

#include <limits.h>

#include <mslang/error.h>

#include "object/ms_string.h"
#include "vm/ms_builtin.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"

static void msFormatRestoreRoots(MsState* L, size_t rootDepth) {
  while (L->gc.rootCount > rootDepth) {
    msVmRootPop(L);
  }
}

static MsResult msFormatPut(MsState* L, struct MsStrBuf* out, const char* data, size_t len) {
  MsResult result = msStrBufPut(out, data, len);
  if (result == MS_ERROR_OOM) {
    msStateSetOom(L);
  } else if (result != MS_OK) {
    msRaiseRuntimeError(L, "invalid string buffer append");
  }
  return result;
}

static MsResult msFormatPutRune(MsState* L, struct MsStrBuf* out, uint32_t rune) {
  MsResult result = msStrBufPutRune(out, rune);
  if (result == MS_ERROR_OOM) {
    msStateSetOom(L);
  } else if (result != MS_OK) {
    msRaiseValueError(L, "invalid fill rune U+%04X", (unsigned int)rune);
  }
  return result;
}

static MsResult msFormatPad(MsState* L, struct MsStrBuf* out, uint32_t fill, uint64_t count) {
  for (uint64_t i = 0; i < count; ++i) {
    MsResult result = msFormatPutRune(L, out, fill);
    if (result != MS_OK) {
      return result;
    }
  }
  return MS_OK;
}

void msFormatSpecInit(struct MsFormatSpec* spec) {
  if (spec == NULL) {
    return;
  }
  *spec = (struct MsFormatSpec){
    .fill = ' ',
    .align = 0,
    .sign = 0,
    .alternate = false,
    .zeroPad = false,
    .width = -1,
    .precision = -1,
    .type = 0,
  };
}

static size_t msFormatStringPrecision(const char* data, size_t len, int64_t precision) {
  if (precision < 0) {
    return len;
  }
  size_t offset = 0;
  uint64_t count = 0;
  while (offset < len && count < (uint64_t)precision) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(data + offset, len - offset, &rune);
    if (consumed == 0) {
      break;
    }
    offset += (size_t)consumed;
    ++count;
  }
  return offset;
}

static MsResult msFormatCheckStringSpec(MsState* L, const struct MsFormatSpec* spec) {
  if (spec->type != 0 && spec->type != 's') {
    msRaiseValueError(L, "unsupported format type '%c'", spec->type);
    return MS_ERROR_RUNTIME;
  }
  if (spec->width < -1 || spec->precision < -1) {
    msRaiseValueError(L, "format width and precision must be non-negative");
    return MS_ERROR_RUNTIME;
  }
  if (spec->sign != 0 || spec->alternate) {
    msRaiseValueError(L, "sign and alternate form are invalid for string formatting");
    return MS_ERROR_RUNTIME;
  }
  if (spec->align == '=') {
    msRaiseValueError(L, "'=' alignment is invalid for string formatting");
    return MS_ERROR_RUNTIME;
  }
  if (spec->align != 0 && spec->align != '<' && spec->align != '>' && spec->align != '^') {
    msRaiseValueError(L, "invalid format alignment");
    return MS_ERROR_RUNTIME;
  }
  char encoded[4];
  if (msUtf8EncodeRune(spec->fill, encoded) == 0) {
    msRaiseValueError(L, "invalid fill rune U+%04X", (unsigned int)spec->fill);
    return MS_ERROR_RUNTIME;
  }
  return MS_OK;
}

MsResult msFormatValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec, struct MsStrBuf* out) {
  if (L == NULL || value == NULL || spec == NULL || out == NULL) {
    return MS_ERROR_RUNTIME;
  }
  MsResult result = msFormatCheckStringSpec(L, spec);
  if (result != MS_OK) {
    return result;
  }
  struct MsObject* textObject = msObjectStr(L, value);
  if (textObject == NULL) {
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  result = msVmRootPush(L, textObject);
  if (result != MS_OK) {
    return result;
  }
  const struct MsString* text = (const struct MsString*)textObject;
  const char* data = msStringData(text);
  size_t len = msFormatStringPrecision(data, msStringByteLen(text), spec->precision);
  size_t runeCount = msUtf8RuneCount(data, len);
  uint64_t padding = 0;
  if (spec->width > 0 && (uint64_t)spec->width > (uint64_t)runeCount) {
    padding = (uint64_t)spec->width - (uint64_t)runeCount;
  }
  char align = spec->align;
  uint32_t fill = spec->fill;
  if (spec->zeroPad && align != '<') {
    fill = '0';
    if (align == 0) {
      align = '>';
    }
  }
  if (align == 0) {
    align = '<';
  }
  uint64_t left = align == '>' ? padding : 0;
  uint64_t right = align == '<' ? padding : 0;
  if (align == '^') {
    left = padding / 2;
    right = padding - left;
  }
  result = msFormatPad(L, out, fill, left);
  if (result == MS_OK) {
    result = msFormatPut(L, out, data, len);
  }
  if (result == MS_OK) {
    result = msFormatPad(L, out, fill, right);
  }
  msFormatRestoreRoots(L, rootDepth);
  return result;
}

static bool msFormatParseDecimal(MsState* L, const char* fmt, size_t fmtLen, size_t* offset,
    int64_t* valueOut) {
  int64_t value = 0;
  while (*offset < fmtLen && fmt[*offset] >= '0' && fmt[*offset] <= '9') {
    int digit = fmt[*offset] - '0';
    if (value > (INT32_MAX - digit) / 10) {
      msRaiseValueError(L, "format width or precision exceeds INT32_MAX");
      return false;
    }
    value = value * 10 + digit;
    ++*offset;
  }
  *valueOut = value;
  return true;
}

static MsResult msFormatGoPercent(MsState* L, const char* fmt, size_t fmtLen, size_t* offset,
    int64_t argc, MsObject** args, int64_t* argIndex, struct MsStrBuf* out) {
  ++*offset;
  if (*offset >= fmtLen) {
    msRaiseValueError(L, "dangling %% in format string");
    return MS_ERROR_RUNTIME;
  }
  if (fmt[*offset] == '%') {
    ++*offset;
    return msFormatPut(L, out, "%", 1);
  }
  struct MsFormatSpec spec;
  msFormatSpecInit(&spec);
  bool modified = false;
  bool parsing = true;
  while (*offset < fmtLen && parsing) {
    switch (fmt[*offset]) {
      case '-':
        spec.align = '<';
        modified = true;
        ++*offset;
        break;
      case '+':
      case ' ':
        spec.sign = fmt[*offset];
        modified = true;
        ++*offset;
        break;
      case '#':
        spec.alternate = true;
        modified = true;
        ++*offset;
        break;
      case '0':
        spec.zeroPad = true;
        modified = true;
        ++*offset;
        break;
      default:
        parsing = false;
        break;
    }
  }
  if (*offset < fmtLen && fmt[*offset] >= '1' && fmt[*offset] <= '9') {
    modified = true;
    if (!msFormatParseDecimal(L, fmt, fmtLen, offset, &spec.width)) {
      return MS_ERROR_RUNTIME;
    }
  }
  if (*offset < fmtLen && fmt[*offset] == '.') {
    modified = true;
    ++*offset;
    spec.precision = 0;
    if (!msFormatParseDecimal(L, fmt, fmtLen, offset, &spec.precision)) {
      return MS_ERROR_RUNTIME;
    }
  }
  if (*offset >= fmtLen) {
    msRaiseValueError(L, "dangling %% in format string");
    return MS_ERROR_RUNTIME;
  }
  char verb = fmt[*offset];
  ++*offset;
  if (verb == '%') {
    if (modified) {
      msRaiseValueError(L, "%%%% does not accept format modifiers");
      return MS_ERROR_RUNTIME;
    }
    return msFormatPut(L, out, "%", 1);
  }
  if (verb != 'v' && verb != 's') {
    msRaiseValueError(L, "unknown format verb '%%%c'", verb);
    return MS_ERROR_RUNTIME;
  }
  if (*argIndex >= argc) {
    msRaiseValueError(L, "not enough arguments for format string");
    return MS_ERROR_RUNTIME;
  }
  spec.type = verb == 's' ? 's' : 0;
  if (spec.width >= 0 && spec.align == 0) {
    spec.align = '>';
  }
  MsResult result = msFormatValue(L, args[*argIndex], &spec, out);
  ++*argIndex;
  return result;
}

MsResult msFormatGo(MsState* L, const char* fmt, size_t fmtLen,
    int64_t argc, MsObject** args, struct MsStrBuf* out) {
  if (L == NULL || out == NULL || (fmt == NULL && fmtLen > 0) || argc < 0 || (argc > 0 && args == NULL)) {
    return MS_ERROR_RUNTIME;
  }
  size_t offset = 0;
  int64_t argIndex = 0;
  while (offset < fmtLen) {
    if (fmt[offset] != '%') {
      size_t literalStart = offset;
      while (offset < fmtLen && fmt[offset] != '%') {
        ++offset;
      }
      MsResult result = msFormatPut(L, out, fmt + literalStart, offset - literalStart);
      if (result != MS_OK) {
        return result;
      }
      continue;
    }
    MsResult result = msFormatGoPercent(L, fmt, fmtLen, &offset, argc, args, &argIndex, out);
    if (result != MS_OK) {
      return result;
    }
  }
  if (argIndex != argc) {
    msRaiseValueError(L, "too many arguments for format string");
    return MS_ERROR_RUNTIME;
  }
  return MS_OK;
}
