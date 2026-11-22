#include "object/ms_str_op.h"

#include <stdbool.h>
#include <string.h>

#include "core/ms_memory.h"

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
