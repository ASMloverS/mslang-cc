#include "object/ms_bigint.h"
#include "object/ms_format.h"

#include <inttypes.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include <mslang/error.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_string.h"
#include "vm/ms_builtin.h"
#include "vm/ms_state_internal.h"
#include "vm/ms_vm.h"

// The interpreter never calls setlocale, so snprintf always uses the C locale.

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

static bool msFormatIsAlign(char value) {
  return value == '<' || value == '>' || value == '^' || value == '=';
}

static bool msFormatIsPyType(char value) {
  return value == 's' || value == 'd' || value == 'b' || value == 'o'
      || value == 'x' || value == 'X' || value == 'e' || value == 'E'
      || value == 'f' || value == 'F' || value == 'g' || value == 'G'
      || value == '%';
}

static bool msFormatParsePyDecimal(const char* text, size_t len, size_t* offset, int64_t* out) {
  int64_t value = 0;
  while (*offset < len && text[*offset] >= '0' && text[*offset] <= '9') {
    int digit = text[*offset] - '0';
    if (value > (INT32_MAX - digit) / 10) {
      return false;
    }
    value = value * 10 + digit;
    ++*offset;
  }
  *out = value;
  return true;
}

MsResult msFormatParsePySpec(const char* spec, size_t specLen,
    struct MsFormatSpec* out, size_t* errAt) {
  if (out == NULL || (spec == NULL && specLen > 0)) {
    return MS_ERROR_RUNTIME;
  }
  if (errAt != NULL) {
    *errAt = 0;
  }
  msFormatSpecInit(out);
  size_t offset = 0;
  uint32_t fill = 0;
  int fillLen = specLen > 0 ? msUtf8DecodeRune(spec, specLen, &fill) : 0;
  if (fillLen > 0 && (size_t)fillLen < specLen && msFormatIsAlign(spec[fillLen])) {
    if (fillLen == 1 && msFormatIsAlign(spec[0])) {
      if (errAt != NULL) {
        *errAt = 1;
      }
      return MS_ERROR_SYNTAX;
    }
    out->fill = fill;
    out->align = spec[fillLen];
    offset = (size_t)fillLen + 1;
  } else if (fillLen == 0 && specLen > 1 && msFormatIsAlign(spec[1])) {
    return MS_ERROR_SYNTAX;
  } else if (specLen > 0 && msFormatIsAlign(spec[0])) {
    out->align = spec[0];
    offset = 1;
  }
  if (offset < specLen && (spec[offset] == '+' || spec[offset] == '-' || spec[offset] == ' ')) {
    out->sign = spec[offset++];
  }
  if (offset < specLen && spec[offset] == '#') {
    out->alternate = true;
    ++offset;
  }
  if (offset < specLen && spec[offset] == '0') {
    out->zeroPad = true;
    ++offset;
  }
  if (offset < specLen && spec[offset] >= '0' && spec[offset] <= '9') {
    size_t widthAt = offset;
    if (!msFormatParsePyDecimal(spec, specLen, &offset, &out->width)) {
      if (errAt != NULL) {
        *errAt = widthAt;
      }
      return MS_ERROR_SYNTAX;
    }
  }
  if (offset < specLen && spec[offset] == '.') {
    ++offset;
    size_t precisionAt = offset;
    if (offset >= specLen || spec[offset] < '0' || spec[offset] > '9'
        || !msFormatParsePyDecimal(spec, specLen, &offset, &out->precision)) {
      if (errAt != NULL) {
        *errAt = precisionAt;
      }
      return MS_ERROR_SYNTAX;
    }
  }
  if (offset < specLen && msFormatIsPyType(spec[offset])) {
    out->type = spec[offset++];
  }
  if (offset != specLen) {
    if (errAt != NULL) {
      *errAt = offset;
    }
    return MS_ERROR_SYNTAX;
  }
  return MS_OK;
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

static bool msFormatIsIntegerType(char type) {
  return type == 'd' || type == 'b' || type == 'o' || type == 'x' || type == 'X';
}

static bool msFormatIsFloatType(char type) {
  return type == 'e' || type == 'E' || type == 'f' || type == 'F'
      || type == 'g' || type == 'G' || type == '%';
}

static bool msFormatIsNumericType(char type) {
  return msFormatIsIntegerType(type) || msFormatIsFloatType(type);
}

static MsResult msFormatCheckCommonSpec(MsState* L, const struct MsFormatSpec* spec) {
  if (spec->width < -1 || spec->precision < -1) {
    msRaiseValueError(L, "format width and precision must be non-negative");
    return MS_ERROR_RUNTIME;
  }
  if (spec->sign != 0 && spec->sign != '+' && spec->sign != '-' && spec->sign != ' ') {
    msRaiseValueError(L, "invalid format sign");
    return MS_ERROR_RUNTIME;
  }
  if (spec->align != 0 && spec->align != '<' && spec->align != '>' && spec->align != '^'
      && spec->align != '=') {
    msRaiseValueError(L, "invalid format alignment");
    return MS_ERROR_RUNTIME;
  }
  if (spec->type != 0 && spec->type != 's' && !msFormatIsNumericType(spec->type)) {
    msRaiseValueError(L, "unsupported format type '%c'", spec->type);
    return MS_ERROR_RUNTIME;
  }
  char encoded[4];
  if (msUtf8EncodeRune(spec->fill, encoded) == 0) {
    msRaiseValueError(L, "invalid fill rune U+%04X", (unsigned int)spec->fill);
    return MS_ERROR_RUNTIME;
  }
  return MS_OK;
}

static MsResult msFormatCheckStringSpec(MsState* L, const struct MsFormatSpec* spec) {
  MsResult result = msFormatCheckCommonSpec(L, spec);
  if (result != MS_OK) {
    return result;
  }
  if (spec->sign != 0 || spec->alternate) {
    msRaiseValueError(L, "sign and alternate form are invalid for string formatting");
    return MS_ERROR_RUNTIME;
  }
  if (spec->align == '=') {
    msRaiseValueError(L, "'=' alignment is invalid for string formatting");
    return MS_ERROR_RUNTIME;
  }
  return MS_OK;
}

static MsResult msFormatCheckNumericSpec(MsState* L, const struct MsFormatSpec* spec) {
  MsResult result = msFormatCheckCommonSpec(L, spec);
  if (result != MS_OK) {
    return result;
  }
  if (msFormatIsIntegerType(spec->type) && spec->precision >= 0) {
    msRaiseValueError(L, "precision is invalid for integer formatting");
    return MS_ERROR_RUNTIME;
  }
  if (spec->type == 'd' && spec->alternate) {
    msRaiseValueError(L, "alternate form is invalid for decimal formatting");
    return MS_ERROR_RUNTIME;
  }
  if (msFormatIsFloatType(spec->type) && spec->precision > INT32_MAX) {
    msRaiseValueError(L, "format precision exceeds INT32_MAX");
    return MS_ERROR_RUNTIME;
  }
  return MS_OK;
}

struct MsFormatParts {
  char sign;
  const char* prefix;
  size_t prefixLen;
  const char* body;
  size_t bodyLen;
  char suffix;
};

static MsResult msFormatWriteField(MsState* L, const struct MsFormatParts* parts,
    const struct MsFormatSpec* spec, bool numeric, struct MsStrBuf* out) {
  struct MsStrBuf text;
  msStrBufInit(&text);
  size_t prefixBytes = 0;
  MsResult result = MS_OK;
  if (parts->sign != 0) {
    result = msFormatPut(L, &text, &parts->sign, 1);
    ++prefixBytes;
  }
  if (result == MS_OK && parts->prefixLen > 0) {
    result = msFormatPut(L, &text, parts->prefix, parts->prefixLen);
    prefixBytes += parts->prefixLen;
  }
  if (result == MS_OK) {
    result = msFormatPut(L, &text, parts->body, parts->bodyLen);
  }
  if (result == MS_OK && parts->suffix != 0) {
    result = msFormatPut(L, &text, &parts->suffix, 1);
  }
  if (result != MS_OK) {
    msStrBufFree(&text);
    return result;
  }

  uint64_t contentWidth = (uint64_t)msUtf8RuneCount(text.data, text.len);
  uint64_t padding = 0;
  if (spec->width > 0 && (uint64_t)spec->width > contentWidth) {
    padding = (uint64_t)spec->width - contentWidth;
  }
  char align = spec->align;
  uint32_t fill = spec->fill;
  if (spec->zeroPad && align != '<') {
    fill = '0';
    if (numeric) {
      align = '=';
    } else if (align == 0) {
      align = '>';
    }
  }
  if (align == 0) {
    align = numeric ? '>' : '<';
  }
  uint64_t left = align == '>' ? padding : 0;
  uint64_t right = align == '<' ? padding : 0;
  if (align == '^') {
    left = padding / 2;
    right = padding - left;
  }
  result = msFormatPad(L, out, fill, left);
  if (result == MS_OK && align == '=') {
    result = msFormatPut(L, out, text.data, prefixBytes);
    if (result == MS_OK) {
      result = msFormatPad(L, out, fill, padding);
    }
    if (result == MS_OK) {
      result = msFormatPut(L, out, text.data + prefixBytes, text.len - prefixBytes);
    }
  } else if (result == MS_OK) {
    result = msFormatPut(L, out, text.data, text.len);
  }
  if (result == MS_OK) {
    result = msFormatPad(L, out, fill, right);
  }
  msStrBufFree(&text);
  return result;
}

static MsResult msFormatStringValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec,
    struct MsStrBuf* out) {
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
  struct MsFormatParts parts = {
    .sign = 0,
    .prefix = NULL,
    .prefixLen = 0,
    .body = msStringData(text),
    .bodyLen = msFormatStringPrecision(msStringData(text), msStringByteLen(text), spec->precision),
    .suffix = 0,
  };
  result = msFormatWriteField(L, &parts, spec, false, out);
  msFormatRestoreRoots(L, rootDepth);
  return result;
}

static size_t msFormatIntegerMagnitude(char* out, uint64_t magnitude, unsigned int base,
    bool uppercase) {
  const char* alphabet = uppercase ? "0123456789ABCDEF" : "0123456789abcdef";
  char reversed[64];
  size_t len = 0;
  do {
    reversed[len++] = alphabet[magnitude % base];
    magnitude /= base;
  } while (magnitude != 0);
  for (size_t i = 0; i < len; ++i) {
    out[i] = reversed[len - i - 1];
  }
  return len;
}

static char msFormatNumericSign(bool negative, char requested) {
  if (negative) {
    return '-';
  }
  return requested == '+' || requested == ' ' ? requested : 0;
}

static MsResult msFormatIntegerValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec,
    struct MsStrBuf* out) {
  MsObjTag tag = msObjectTag(value);
  if (tag != MS_TYPE_INT && tag != MS_TYPE_BOOL) {
    msRaiseValueError(L, "integer format requires an int or bool");
    return MS_ERROR_RUNTIME;
  }
  bool isBig = tag == MS_TYPE_INT && msIntIsBig(value);
  int64_t number = isBig ? 0 : tag == MS_TYPE_BOOL ? (msBoolValue(value) ? 1 : 0) : msIntWordValue(value);
  bool negative = isBig ? ((const struct MsBigInt*)value)->sign < 0 : number < 0;
  uint64_t magnitude = !isBig && negative ? (uint64_t)(-(number + 1)) + 1 : (uint64_t)number;
  unsigned int base = 10;
  const char* prefix = NULL;
  size_t prefixLen = 0;
  switch (spec->type) {
    case 'b':
      base = 2;
      prefix = "0b";
      break;
    case 'o':
      base = 8;
      prefix = "0o";
      break;
    case 'x':
      base = 16;
      prefix = "0x";
      break;
    case 'X':
      base = 16;
      prefix = "0X";
      break;
    case 'd':
      break;
    default:
      MS_UNREACHABLE();
  }
  if (!spec->alternate) {
    prefixLen = 0;
  } else if (prefix != NULL) {
    prefixLen = 2;
  }
  char digits[64];
  struct MsStrBuf bigDigits;
  msStrBufInit(&bigDigits);
  const char* body = digits;
  size_t bodyLen = 0;
  if (isBig) {
    MsResult result = msBigintFormat(value, (int)base, &bigDigits);
    if (result != MS_OK) {
      msStrBufFree(&bigDigits);
      if (result == MS_ERROR_OOM) {
        msStateSetOom(L);
      }
      return result;
    }
    size_t offset = negative ? 1 : 0;
    body = bigDigits.data + offset;
    bodyLen = bigDigits.len - offset;
    if (spec->type == 'X') {
      for (size_t i = offset; i < bigDigits.len; ++i) {
        if (bigDigits.data[i] >= 'a' && bigDigits.data[i] <= 'f') {
          bigDigits.data[i] = (char)(bigDigits.data[i] - 'a' + 'A');
        }
      }
    }
  } else {
    bodyLen = msFormatIntegerMagnitude(digits, magnitude, base, spec->type == 'X');
  }
  struct MsFormatParts parts = {
    .sign = msFormatNumericSign(negative, spec->sign),
    .prefix = prefix,
    .prefixLen = prefixLen,
    .body = body,
    .bodyLen = bodyLen,
    .suffix = 0,
  };
  MsResult result = msFormatWriteField(L, &parts, spec, true, out);
  msStrBufFree(&bigDigits);
  return result;
}

static MsResult msFormatFloatValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec,
    struct MsStrBuf* out) {
  MsObjTag tag = msObjectTag(value);
  if (tag != MS_TYPE_INT && tag != MS_TYPE_BOOL && tag != MS_TYPE_FLOAT) {
    msRaiseValueError(L, "float format requires an int, bool, or float");
    return MS_ERROR_RUNTIME;
  }
  double number = 0.0;
  if (tag == MS_TYPE_FLOAT) {
    number = msFloatValue(value);
  } else if (tag == MS_TYPE_INT) {
    bool overflow = false;
    number = msIntToDouble(value, &overflow);
  } else {
    number = msBoolValue(value) ? 1.0 : 0.0;
  }
  char type = spec->type;
  if (type == '%') {
    number *= 100.0;
    type = 'f';
  }
  int precision = spec->precision < 0 ? 6 : (int)spec->precision;
  char format[6];
  size_t formatLen = 0;
  format[formatLen++] = '%';
  if (spec->alternate) {
    format[formatLen++] = '#';
  }
  format[formatLen++] = '.';
  format[formatLen++] = '*';
  format[formatLen++] = type;
  format[formatLen] = '\0';
  int needed = snprintf(NULL, 0, format, precision, number);
  if (needed < 0) {
    msRaiseRuntimeError(L, "failed to measure float formatting output");
    return MS_ERROR_RUNTIME;
  }
  size_t textSize = (size_t)needed + 1;
  char* text = (char*)msAlloc(textSize);
  if (text == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  int written = snprintf(text, textSize, format, precision, number);
  if (written < 0 || written != needed) {
    msFree(text);
    msRaiseRuntimeError(L, "failed to format float");
    return MS_ERROR_RUNTIME;
  }
  MS_ASSERT(strchr(text, ',') == NULL);
  bool negative = text[0] == '-';
  struct MsFormatParts parts = {
    .sign = msFormatNumericSign(negative, spec->sign),
    .prefix = NULL,
    .prefixLen = 0,
    .body = text + (negative ? 1 : 0),
    .bodyLen = (size_t)needed - (negative ? 1 : 0),
    .suffix = spec->type == '%' ? '%' : 0,
  };
  MsResult result = msFormatWriteField(L, &parts, spec, true, out);
  msFree(text);
  return result;
}

MsResult msFormatValue(MsState* L, MsObject* value, const struct MsFormatSpec* spec, struct MsStrBuf* out) {
  if (L == NULL || value == NULL || spec == NULL || out == NULL) {
    return MS_ERROR_RUNTIME;
  }
  if (!msFormatIsNumericType(spec->type)) {
    return msFormatStringValue(L, value, spec, out);
  }
  MsResult result = msFormatCheckNumericSpec(L, spec);
  if (result != MS_OK) {
    return result;
  }
  if (msFormatIsIntegerType(spec->type)) {
    return msFormatIntegerValue(L, value, spec, out);
  }
  return msFormatFloatValue(L, value, spec, out);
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

static MsResult msFormatGoText(MsState* L, const char* data, size_t len,
    const struct MsFormatSpec* spec, struct MsStrBuf* out) {
  struct MsObject* text = msNewStringN(L, data, len);
  if (text == NULL) {
    return msStateErrorResult(L);
  }
  size_t rootDepth = L->gc.rootCount;
  MsResult result = msVmRootPush(L, text);
  if (result == MS_OK) {
    result = msFormatValue(L, text, spec, out);
  }
  msFormatRestoreRoots(L, rootDepth);
  return result;
}

static MsResult msFormatGoQuote(MsState* L, MsObject* value, const struct MsFormatSpec* spec,
    struct MsStrBuf* out) {
  if (msObjectTag(value) != MS_TYPE_STRING) {
    msRaiseValueError(L, "quoted string format requires a str");
    return MS_ERROR_RUNTIME;
  }
  static const char hex[] = "0123456789abcdef";
  const struct MsString* text = (const struct MsString*)value;
  const char* data = msStringData(text);
  size_t len = msStringByteLen(text);
  struct MsStrBuf quoted;
  msStrBufInit(&quoted);
  MsResult result = msFormatPut(L, &quoted, "\"", 1);
  for (size_t i = 0; result == MS_OK && i < len; ++i) {
    unsigned char byte = (unsigned char)data[i];
    const char* escaped = data + i;
    size_t escapedLen = 1;
    char control[4];
    switch (byte) {
      case '\\':
        escaped = "\\\\";
        escapedLen = 2;
        break;
      case '"':
        escaped = "\\\"";
        escapedLen = 2;
        break;
      case '\n':
        escaped = "\\n";
        escapedLen = 2;
        break;
      case '\t':
        escaped = "\\t";
        escapedLen = 2;
        break;
      case '\r':
        escaped = "\\r";
        escapedLen = 2;
        break;
      default:
        if (byte < 0x20 || byte == 0x7f) {
          control[0] = '\\';
          control[1] = 'x';
          control[2] = hex[byte >> 4];
          control[3] = hex[byte & 0x0f];
          escaped = control;
          escapedLen = 4;
        }
        break;
    }
    result = msFormatPut(L, &quoted, escaped, escapedLen);
  }
  if (result == MS_OK) {
    result = msFormatPut(L, &quoted, "\"", 1);
  }
  if (result == MS_OK) {
    result = msFormatGoText(L, quoted.data, quoted.len, spec, out);
  }
  msStrBufFree(&quoted);
  return result;
}

static MsResult msFormatGoPointer(MsState* L, MsObject* value, const struct MsFormatSpec* spec,
    struct MsStrBuf* out) {
  char text[2 + sizeof(uintptr_t) * 2 + 1];
  int len = snprintf(text, sizeof(text), "0x%" PRIxPTR, (uintptr_t)value);
  if (len < 0 || (size_t)len >= sizeof(text)) {
    msRaiseRuntimeError(L, "failed to format pointer");
    return MS_ERROR_RUNTIME;
  }
  return msFormatGoText(L, text, (size_t)len, spec, out);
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
  if (verb != 'v' && verb != 's' && verb != 'd' && verb != 'f'
      && verb != 'x' && verb != 'o' && verb != 'b' && verb != 'q'
      && verb != 't' && verb != 'p') {
    msRaiseValueError(L, "unknown format verb '%%%c'", verb);
    return MS_ERROR_RUNTIME;
  }
  if (*argIndex >= argc) {
    msRaiseValueError(L, "not enough arguments for format string");
    return MS_ERROR_RUNTIME;
  }
  MsObject* value = args[*argIndex];
  if (verb == 't' && msObjectTag(value) != MS_TYPE_BOOL) {
    msRaiseValueError(L, "bool format requires a bool");
    return MS_ERROR_RUNTIME;
  }
  spec.type = verb == 'v' ? 0 : verb;
  if (verb == 'q' || verb == 't' || verb == 'p') {
    spec.type = 's';
  }
  if (spec.width >= 0 && spec.align == 0) {
    spec.align = '>';
  }
  MsResult result = MS_OK;
  if (verb == 'q') {
    result = msFormatGoQuote(L, value, &spec, out);
  } else if (verb == 'p') {
    result = msFormatGoPointer(L, value, &spec, out);
  } else {
    result = msFormatValue(L, value, &spec, out);
  }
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
