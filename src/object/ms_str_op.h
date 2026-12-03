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
size_t msUtf8RuneToByteIndex(const char* s, size_t len, size_t runeIndex);
size_t msUtf8ByteToRuneIndex(const char* s, size_t len, size_t byteOff);

uint32_t msUnicodeToUpperRune(uint32_t rune);
uint32_t msUnicodeToLowerRune(uint32_t rune);
bool msUnicodeIsSpace(uint32_t rune);

MsResult msStrOpToUpper(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpToLower(const char* s, size_t len, struct MsStrBuf* out);
MsResult msStrOpTitle(const char* s, size_t len, struct MsStrBuf* out);

int64_t msStrOpIndex(const char* s, size_t sLen, const char* sub, size_t subLen);
int64_t msStrOpLastIndex(const char* s, size_t sLen, const char* sub, size_t subLen);
size_t msStrOpCount(const char* s, size_t sLen, const char* sub, size_t subLen);
MsResult msStrOpSplit(const char* s, size_t sLen, const char* sep, size_t sepLen,
    int64_t maxPieces, struct MsStrSlice** out, size_t* outCount);
MsResult msStrOpFields(const char* s, size_t sLen, struct MsStrSlice** out, size_t* outCount);

MsResult msStrOpReplace(const char* s, size_t sLen, const char* oldS, size_t oldLen,
    const char* newS, size_t newLen, int64_t n, struct MsStrBuf* out);
struct MsStrSlice msStrOpTrimSpace(const char* s, size_t len);
struct MsStrSlice msStrOpTrimCutset(const char* s, size_t len, const char* cutset, size_t cutsetLen);
MsResult msStrOpRepeat(const char* s, size_t len, int64_t n, struct MsStrBuf* out);
MsResult msStrOpPadLeft(const char* s, size_t len, int64_t width, uint32_t padRune, struct MsStrBuf* out);
MsResult msStrOpPadRight(const char* s, size_t len, int64_t width, uint32_t padRune, struct MsStrBuf* out);

#endif  // MSLANG_SRC_OBJECT_MS_STR_OP_H_
