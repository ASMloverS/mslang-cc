#ifndef MSLANG_SRC_OBJECT_MS_STR_OP_H_
#define MSLANG_SRC_OBJECT_MS_STR_OP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <mslang/state.h>

struct MsStrBuf {
  char* data;
  size_t len;
  size_t cap;
};

struct MsStrSlice {
  const char* data;
  size_t len;
};

void msStrBufInit(struct MsStrBuf* buf);
void msStrBufFree(struct MsStrBuf* buf);
MsResult msStrBufPut(struct MsStrBuf* buf, const char* data, size_t len);
MsResult msStrBufPutRune(struct MsStrBuf* buf, uint32_t rune);

int msUtf8DecodeRune(const char* p, size_t len, uint32_t* runeOut);
int msUtf8EncodeRune(uint32_t rune, char* out);
size_t msUtf8RuneCount(const char* s, size_t len);
size_t msUtf8ByteToRuneIndex(const char* s, size_t len, size_t byteOff);

uint32_t msUnicodeToUpperRune(uint32_t rune);
uint32_t msUnicodeToLowerRune(uint32_t rune);
bool msUnicodeIsSpace(uint32_t rune);

MsResult msStrOpToUpper(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpToLower(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpTitle(const char* s, size_t len, struct MsStrBuf* out);

#endif  // MSLANG_SRC_OBJECT_MS_STR_OP_H_
