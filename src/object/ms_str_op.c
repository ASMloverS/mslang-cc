#include "object/ms_str_op.h"

#include <stdbool.h>
#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"

struct MsUnicodeCaseRange {
  uint32_t first;
  uint32_t last;
  int32_t delta;
  uint8_t alternating;
};

#include "object/ms_case_table.c"

void msStrBufInit(struct MsStrBuf* buf) {
  if (buf == NULL) {
    return;
  }
  buf->data = NULL;
  buf->len = 0;
  buf->cap = 0;
}

void msStrBufFree(struct MsStrBuf* buf) {
  if (buf == NULL) {
    return;
  }
  msFree(buf->data);
  msStrBufInit(buf);
}

MsResult msStrBufPut(struct MsStrBuf* buf, const char* data, size_t len) {
  if (buf == NULL || (data == NULL && len > 0)) {
    return MS_ERROR_RUNTIME;
  }
  if (len > SIZE_MAX - buf->len) {
    return MS_ERROR_OOM;
  }
  size_t required = buf->len + len;
  if (required > buf->cap) {
    size_t newCap = buf->cap == 0 ? 64 : buf->cap;
    while (newCap < required) {
      if (newCap > SIZE_MAX / 2) {
        newCap = required;
        break;
      }
      newCap *= 2;
    }
    char* newData = (char*)msRealloc(buf->data, newCap);
    if (newData == NULL) {
      return MS_ERROR_OOM;
    }
    buf->data = newData;
    buf->cap = newCap;
  }
  if (len > 0) {
    memcpy(buf->data + buf->len, data, len);
  }
  buf->len = required;
  return MS_OK;
}

MsResult msStrBufPutRune(struct MsStrBuf* buf, uint32_t rune) {
  char encoded[4];
  int len = msUtf8EncodeRune(rune, encoded);
  if (len == 0) {
    return MS_ERROR_RUNTIME;
  }
  return msStrBufPut(buf, encoded, (size_t)len);
}

static bool msUtf8IsContinuation(unsigned char byte) {
  return (byte & 0xc0) == 0x80;
}

int msUtf8DecodeRune(const char* p, size_t len, uint32_t* runeOut) {
  if (p == NULL || runeOut == NULL || len == 0) {
    return 0;
  }
  const unsigned char* bytes = (const unsigned char*)p;
  unsigned char first = bytes[0];
  if (first <= 0x7f) {
    *runeOut = first;
    return 1;
  }
  if (first >= 0xc2 && first <= 0xdf) {
    if (len < 2 || !msUtf8IsContinuation(bytes[1])) {
      return 0;
    }
    *runeOut = ((uint32_t)(first & 0x1f) << 6) | (uint32_t)(bytes[1] & 0x3f);
    return 2;
  }
  if (first >= 0xe0 && first <= 0xef) {
    if (len < 3 || !msUtf8IsContinuation(bytes[1]) || !msUtf8IsContinuation(bytes[2])) {
      return 0;
    }
    if ((first == 0xe0 && bytes[1] < 0xa0) || (first == 0xed && bytes[1] >= 0xa0)) {
      return 0;
    }
    *runeOut = ((uint32_t)(first & 0x0f) << 12)
        | ((uint32_t)(bytes[1] & 0x3f) << 6)
        | (uint32_t)(bytes[2] & 0x3f);
    return 3;
  }
  if (first >= 0xf0 && first <= 0xf4) {
    if (len < 4 || !msUtf8IsContinuation(bytes[1]) || !msUtf8IsContinuation(bytes[2])
        || !msUtf8IsContinuation(bytes[3])) {
      return 0;
    }
    if ((first == 0xf0 && bytes[1] < 0x90) || (first == 0xf4 && bytes[1] >= 0x90)) {
      return 0;
    }
    *runeOut = ((uint32_t)(first & 0x07) << 18)
        | ((uint32_t)(bytes[1] & 0x3f) << 12)
        | ((uint32_t)(bytes[2] & 0x3f) << 6)
        | (uint32_t)(bytes[3] & 0x3f);
    return 4;
  }
  return 0;
}

int msUtf8EncodeRune(uint32_t rune, char* out) {
  if (out == NULL || rune > 0x10ffff || (rune >= 0xd800 && rune <= 0xdfff)) {
    return 0;
  }
  if (rune <= 0x7f) {
    out[0] = (char)rune;
    return 1;
  }
  if (rune <= 0x7ff) {
    out[0] = (char)(0xc0 | (rune >> 6));
    out[1] = (char)(0x80 | (rune & 0x3f));
    return 2;
  }
  if (rune <= 0xffff) {
    out[0] = (char)(0xe0 | (rune >> 12));
    out[1] = (char)(0x80 | ((rune >> 6) & 0x3f));
    out[2] = (char)(0x80 | (rune & 0x3f));
    return 3;
  }
  out[0] = (char)(0xf0 | (rune >> 18));
  out[1] = (char)(0x80 | ((rune >> 12) & 0x3f));
  out[2] = (char)(0x80 | ((rune >> 6) & 0x3f));
  out[3] = (char)(0x80 | (rune & 0x3f));
  return 4;
}

size_t msUtf8RuneCount(const char* s, size_t len) {
  size_t offset = 0;
  size_t count = 0;
  while (offset < len) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    if (consumed == 0) {
      break;
    }
    offset += (size_t)consumed;
    ++count;
  }
  return count;
}

size_t msUtf8RuneToByteIndex(const char* s, size_t len, size_t runeIndex) {
  size_t offset = 0;
  size_t count = 0;
  while (offset < len && count < runeIndex) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    if (consumed <= 0) {
      return len;
    }
    offset += (size_t)consumed;
    ++count;
  }
  return offset;
}

size_t msUtf8ByteToRuneIndex(const char* s, size_t len, size_t byteOff) {
  if (byteOff > len) {
    byteOff = len;
  }
  size_t offset = 0;
  size_t count = 0;
  while (offset < byteOff) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    if (consumed == 0 || (size_t)consumed > byteOff - offset) {
      break;
    }
    offset += (size_t)consumed;
    ++count;
  }
  return count;
}

static uint32_t msUnicodeMapRune(uint32_t rune, const struct MsUnicodeCaseRange* ranges,
    size_t rangeCount) {
  size_t low = 0;
  size_t high = rangeCount;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    const struct MsUnicodeCaseRange* range = &ranges[middle];
    if (rune < range->first) {
      high = middle;
    } else if (rune > range->last) {
      low = middle + 1;
    } else {
      if (range->alternating != 0 && ((rune - range->first) & 1u) != 0) {
        return rune;
      }
      return (uint32_t)((int64_t)rune + range->delta);
    }
  }
  return rune;
}

uint32_t msUnicodeToUpperRune(uint32_t rune) {
  if (rune >= 'a' && rune <= 'z') {
    return rune - ('a' - 'A');
  }
  if (rune < 0x80) {
    return rune;
  }
  return msUnicodeMapRune(rune, msUnicodeUpperRanges, MS_ARRAY_LEN(msUnicodeUpperRanges));
}

uint32_t msUnicodeToLowerRune(uint32_t rune) {
  if (rune >= 'A' && rune <= 'Z') {
    return rune + ('a' - 'A');
  }
  if (rune < 0x80) {
    return rune;
  }
  return msUnicodeMapRune(rune, msUnicodeLowerRanges, MS_ARRAY_LEN(msUnicodeLowerRanges));
}

bool msUnicodeIsSpace(uint32_t rune) {
  size_t low = 0;
  size_t high = MS_ARRAY_LEN(msUnicodeWhiteSpace);
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    if (rune < msUnicodeWhiteSpace[middle]) {
      high = middle;
    } else if (rune > msUnicodeWhiteSpace[middle]) {
      low = middle + 1;
    } else {
      return true;
    }
  }
  return false;
}

static MsResult msStrOpMapCase(const char* s, size_t len, struct MsStrBuf* out, bool uppercase) {
  size_t offset = 0;
  while (offset < len) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return MS_ERROR_RUNTIME;
    }
    uint32_t mapped = uppercase ? msUnicodeToUpperRune(rune) : msUnicodeToLowerRune(rune);
    MsResult result = msStrBufPutRune(out, mapped);
    if (result != MS_OK) {
      return result;
    }
    offset += (size_t)consumed;
  }
  return MS_OK;
}

MsResult msStrOpToUpper(const char* s, size_t len, struct MsStrBuf* out) {
  return msStrOpMapCase(s, len, out, true);
}

MsResult msStrOpToLower(const char* s, size_t len, struct MsStrBuf* out) {
  return msStrOpMapCase(s, len, out, false);
}

MsResult msStrOpTitle(const char* s, size_t len, struct MsStrBuf* out) {
  size_t offset = 0;
  bool wordStart = true;
  while (offset < len) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return MS_ERROR_RUNTIME;
    }
    uint32_t mapped = rune;
    if (msUnicodeIsSpace(rune)) {
      wordStart = true;
    } else {
      mapped = wordStart ? msUnicodeToUpperRune(rune) : msUnicodeToLowerRune(rune);
      wordStart = false;
    }
    MsResult result = msStrBufPutRune(out, mapped);
    if (result != MS_OK) {
      return result;
    }
    offset += (size_t)consumed;
  }
  return MS_OK;
}

int64_t msStrOpIndex(const char* s, size_t sLen, const char* sub, size_t subLen) {
  if (subLen == 0) {
    return 0;
  }
  if (subLen > sLen) {
    return -1;
  }
  for (size_t i = 0; i <= sLen - subLen; ++i) {
    if (s[i] == sub[0] && memcmp(s + i, sub, subLen) == 0) {
      return (int64_t)i;
    }
  }
  return -1;
}

int64_t msStrOpLastIndex(const char* s, size_t sLen, const char* sub, size_t subLen) {
  if (subLen == 0) {
    return (int64_t)sLen;
  }
  if (subLen > sLen) {
    return -1;
  }
  size_t i = sLen - subLen;
  for (;;) {
    if (s[i] == sub[0] && memcmp(s + i, sub, subLen) == 0) {
      return (int64_t)i;
    }
    if (i == 0) {
      return -1;
    }
    --i;
  }
}

size_t msStrOpCount(const char* s, size_t sLen, const char* sub, size_t subLen) {
  if (subLen == 0) {
    return msUtf8RuneCount(s, sLen) + 1;
  }
  size_t count = 0;
  size_t offset = 0;
  while (offset <= sLen && subLen <= sLen - offset) {
    int64_t match = msStrOpIndex(s + offset, sLen - offset, sub, subLen);
    if (match < 0) {
      break;
    }
    ++count;
    offset += (size_t)match + subLen;
  }
  return count;
}

static size_t msStrOpSplitCount(const char* s, size_t sLen, const char* sep, size_t sepLen,
    int64_t maxPieces) {
  if (maxPieces == 0) {
    return 0;
  }
  if (maxPieces == 1) {
    return 1;
  }
  if (sLen == 0 && sepLen == 0) {
    return 0;
  }
  if (sepLen == 0) {
    size_t runeCount = msUtf8RuneCount(s, sLen);
    if (maxPieces < 0 || runeCount <= (size_t)maxPieces) {
      return runeCount;
    }
    return (size_t)maxPieces;
  }
  size_t count = 1;
  size_t offset = 0;
  while ((maxPieces < 0 || count < (size_t)maxPieces) && offset <= sLen && sepLen <= sLen - offset) {
    int64_t match = msStrOpIndex(s + offset, sLen - offset, sep, sepLen);
    if (match < 0) {
      break;
    }
    ++count;
    offset += (size_t)match + sepLen;
  }
  return count;
}

MsResult msStrOpSplit(const char* s, size_t sLen, const char* sep, size_t sepLen,
    int64_t maxPieces, struct MsStrSlice** out, size_t* outCount) {
  *out = NULL;
  *outCount = 0;
  size_t count = msStrOpSplitCount(s, sLen, sep, sepLen, maxPieces);
  if (count == 0) {
    return MS_OK;
  }
  if (count > SIZE_MAX / sizeof(struct MsStrSlice)) {
    return MS_ERROR_OOM;
  }
  struct MsStrSlice* slices = msAlloc(count * sizeof(*slices));
  if (slices == NULL) {
    return MS_ERROR_OOM;
  }
  size_t offset = 0;
  for (size_t i = 0; i + 1 < count; ++i) {
    size_t next = offset;
    if (sepLen == 0) {
      uint32_t rune = 0;
      int consumed = msUtf8DecodeRune(s + offset, sLen - offset, &rune);
      MS_ASSERT(consumed > 0);
      if (consumed == 0) {
        msFree(slices);
        return MS_ERROR_RUNTIME;
      }
      next += (size_t)consumed;
    } else {
      int64_t match = msStrOpIndex(s + offset, sLen - offset, sep, sepLen);
      MS_ASSERT(match >= 0);
      if (match < 0) {
        msFree(slices);
        return MS_ERROR_RUNTIME;
      }
      next += (size_t)match + sepLen;
    }
    slices[i] = (struct MsStrSlice){
      .data = s + offset,
      .len = sepLen == 0 ? next - offset : next - offset - sepLen,
    };
    offset = next;
  }
  slices[count - 1] = (struct MsStrSlice){.data = s + offset, .len = sLen - offset};
  *out = slices;
  *outCount = count;
  return MS_OK;
}

MsResult msStrOpFields(const char* s, size_t sLen, struct MsStrSlice** out, size_t* outCount) {
  *out = NULL;
  *outCount = 0;
  size_t count = 0;
  size_t offset = 0;
  bool inField = false;
  while (offset < sLen) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, sLen - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return MS_ERROR_RUNTIME;
    }
    if (!msUnicodeIsSpace(rune) && !inField) {
      ++count;
      inField = true;
    } else if (msUnicodeIsSpace(rune)) {
      inField = false;
    }
    offset += (size_t)consumed;
  }
  if (count == 0) {
    return MS_OK;
  }
  if (count > SIZE_MAX / sizeof(struct MsStrSlice)) {
    return MS_ERROR_OOM;
  }
  struct MsStrSlice* slices = msAlloc(count * sizeof(*slices));
  if (slices == NULL) {
    return MS_ERROR_OOM;
  }
  offset = 0;
  size_t index = 0;
  while (offset < sLen) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, sLen - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      msFree(slices);
      return MS_ERROR_RUNTIME;
    }
    if (msUnicodeIsSpace(rune)) {
      offset += (size_t)consumed;
      continue;
    }
    size_t start = offset;
    while (offset < sLen) {
      consumed = msUtf8DecodeRune(s + offset, sLen - offset, &rune);
      MS_ASSERT(consumed > 0);
      if (consumed == 0) {
        msFree(slices);
        return MS_ERROR_RUNTIME;
      }
      if (msUnicodeIsSpace(rune)) {
        break;
      }
      offset += (size_t)consumed;
    }
    slices[index++] = (struct MsStrSlice){.data = s + start, .len = offset - start};
  }
  *out = slices;
  *outCount = count;
  return MS_OK;
}

MsResult msStrOpReplace(const char* s, size_t sLen, const char* oldS, size_t oldLen,
    const char* newS, size_t newLen, int64_t n, struct MsStrBuf* out) {
  if (n == 0) {
    return msStrBufPut(out, s, sLen);
  }
  if (oldLen == 0) {
    size_t offset = 0;
    int64_t replacements = 0;
    while ((n < 0 || replacements < n) && offset <= sLen) {
      MsResult result = msStrBufPut(out, newS, newLen);
      if (result != MS_OK) {
        return result;
      }
      ++replacements;
      if (offset == sLen) {
        break;
      }
      uint32_t rune = 0;
      int consumed = msUtf8DecodeRune(s + offset, sLen - offset, &rune);
      MS_ASSERT(consumed > 0);
      if (consumed == 0) {
        return MS_ERROR_RUNTIME;
      }
      result = msStrBufPut(out, s + offset, (size_t)consumed);
      if (result != MS_OK) {
        return result;
      }
      offset += (size_t)consumed;
    }
    return msStrBufPut(out, s + offset, sLen - offset);
  }
  size_t offset = 0;
  int64_t replacements = 0;
  while ((n < 0 || replacements < n) && offset <= sLen && oldLen <= sLen - offset) {
    int64_t match = msStrOpIndex(s + offset, sLen - offset, oldS, oldLen);
    if (match < 0) {
      break;
    }
    size_t matchOffset = offset + (size_t)match;
    MsResult result = msStrBufPut(out, s + offset, (size_t)match);
    if (result == MS_OK) {
      result = msStrBufPut(out, newS, newLen);
    }
    if (result != MS_OK) {
      return result;
    }
    offset = matchOffset + oldLen;
    ++replacements;
  }
  return msStrBufPut(out, s + offset, sLen - offset);
}

static bool msStrOpCutsetContains(const char* cutset, size_t cutsetLen, uint32_t expected) {
  size_t offset = 0;
  while (offset < cutsetLen) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(cutset + offset, cutsetLen - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return false;
    }
    if (rune == expected) {
      return true;
    }
    offset += (size_t)consumed;
  }
  return false;
}

static struct MsStrSlice msStrOpTrim(const char* s, size_t len, const char* cutset, size_t cutsetLen,
    bool whitespace) {
  size_t start = 0;
  while (start < len) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + start, len - start, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return (struct MsStrSlice){.data = s, .len = len};
    }
    bool matches = whitespace ? msUnicodeIsSpace(rune) : msStrOpCutsetContains(cutset, cutsetLen, rune);
    if (!matches) {
      break;
    }
    start += (size_t)consumed;
  }
  size_t end = start;
  size_t offset = start;
  while (offset < len) {
    uint32_t rune = 0;
    int consumed = msUtf8DecodeRune(s + offset, len - offset, &rune);
    MS_ASSERT(consumed > 0);
    if (consumed == 0) {
      return (struct MsStrSlice){.data = s, .len = len};
    }
    bool matches = whitespace ? msUnicodeIsSpace(rune) : msStrOpCutsetContains(cutset, cutsetLen, rune);
    if (!matches) {
      end = offset + (size_t)consumed;
    }
    offset += (size_t)consumed;
  }
  return (struct MsStrSlice){.data = s + start, .len = end - start};
}

struct MsStrSlice msStrOpTrimSpace(const char* s, size_t len) {
  return msStrOpTrim(s, len, NULL, 0, true);
}

struct MsStrSlice msStrOpTrimCutset(const char* s, size_t len, const char* cutset, size_t cutsetLen) {
  if (cutsetLen == 0) {
    return (struct MsStrSlice){.data = s, .len = len};
  }
  return msStrOpTrim(s, len, cutset, cutsetLen, false);
}

MsResult msStrOpRepeat(const char* s, size_t len, int64_t n, struct MsStrBuf* out) {
  if (n < 0) {
    return MS_ERROR_RUNTIME;
  }
  if (n == 0 || len == 0) {
    return MS_OK;
  }
  if ((uint64_t)n > SIZE_MAX / len) {
    return MS_ERROR_OOM;
  }
  for (int64_t i = 0; i < n; ++i) {
    MsResult result = msStrBufPut(out, s, len);
    if (result != MS_OK) {
      return result;
    }
  }
  return MS_OK;
}

static MsResult msStrOpPad(const char* s, size_t len, int64_t width, uint32_t padRune,
    struct MsStrBuf* out, bool left) {
  size_t runeCount = msUtf8RuneCount(s, len);
  int64_t padCount = width > 0 && (uint64_t)width > runeCount ? width - (int64_t)runeCount : 0;
  MsResult result = MS_OK;
  if (!left) {
    result = msStrBufPut(out, s, len);
  }
  for (int64_t i = 0; result == MS_OK && i < padCount; ++i) {
    result = msStrBufPutRune(out, padRune);
  }
  if (left && result == MS_OK) {
    result = msStrBufPut(out, s, len);
  }
  return result;
}

MsResult msStrOpPadLeft(const char* s, size_t len, int64_t width, uint32_t padRune,
    struct MsStrBuf* out) {
  return msStrOpPad(s, len, width, padRune, out, true);
}

MsResult msStrOpPadRight(const char* s, size_t len, int64_t width, uint32_t padRune,
    struct MsStrBuf* out) {
  return msStrOpPad(s, len, width, padRune, out, false);
}
