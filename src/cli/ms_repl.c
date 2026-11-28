#define _CRT_SECURE_NO_WARNINGS

#include "cli/ms_repl.h"

#include <ctype.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <mslang/error.h>
#include <mslang/object.h>

#include "compiler/ms_compiler.h"
#include "core/ms_diag.h"
#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "platform/ms_terminal.h"

MS_API MsResult msEvalSourceWithFlags(MsState* L, const char* source, size_t sourceLen,
    const char* chunkName, uint32_t flags);

enum {
  MS_REPL_EXIT_OK = 0,
  MS_REPL_EXIT_OOM = 3,
  MS_REPL_EXIT_IO = 74
};

static int msReplOom(void) {
  fprintf(stderr, "mslang: out of memory\n");
  return MS_REPL_EXIT_OOM;
}

static MsResult msReplAppend(struct MsRepl* repl, const char* data, size_t len) {
  if (len > SIZE_MAX - repl->bufferLen - 1) {
    return MS_ERROR_OOM;
  }
  size_t needed = repl->bufferLen + len + 1;
  if (needed > repl->bufferCap) {
    size_t newCap = repl->bufferCap == 0 ? 4096 : repl->bufferCap;
    while (newCap < needed) {
      if (newCap > SIZE_MAX / 2) {
        newCap = needed;
        break;
      }
      newCap *= 2;
    }
    char* buffer = msRealloc(repl->buffer, newCap);
    if (buffer == NULL) {
      return MS_ERROR_OOM;
    }
    repl->buffer = buffer;
    repl->bufferCap = newCap;
  }
  memcpy(repl->buffer + repl->bufferLen, data, len);
  repl->bufferLen += len;
  repl->buffer[repl->bufferLen] = '\0';
  return MS_OK;
}

static int msReplReadLine(struct MsRepl* repl, bool* outEof) {
  char chunk[4096];
  *outEof = false;
  while (fgets(chunk, sizeof(chunk), repl->in) != NULL) {
    size_t len = strlen(chunk);
    MsResult result = msReplAppend(repl, chunk, len);
    if (result != MS_OK) {
      return MS_REPL_EXIT_OOM;
    }
    if (strchr(chunk, '\n') != NULL) {
      return MS_REPL_EXIT_OK;
    }
    if (feof(repl->in)) {
      *outEof = true;
      return MS_REPL_EXIT_OK;
    }
  }
  if (ferror(repl->in) || !feof(repl->in)) {
    fprintf(stderr, "mslang: input I/O error\n");
    return MS_REPL_EXIT_IO;
  }
  *outEof = true;
  return MS_REPL_EXIT_OK;
}

static MsResult msReplInputComplete(const char* source, size_t len, bool* outComplete) {
  struct MsDiagList diags;
  MsResult result = msDiagListInit(&diags, "<repl>");
  if (result != MS_OK) {
    return result;
  }
  struct MsLexer lexer;
  msLexerInit(&lexer, source, len, "<repl>", &diags);
  int depth = 0;
  bool complete = false;
  while (true) {
    struct MsToken token;
    result = msLexerNext(&lexer, &token);
    if (result != MS_OK || msDiagListCount(&diags) > 0) {
      complete = true;
      break;
    }
    if (token.type == MS_TOKEN_EOF) {
      break;
    }
    switch (token.type) {
      case MS_TOKEN_LEFT_PAREN:
      case MS_TOKEN_LEFT_BRACKET:
      case MS_TOKEN_LEFT_BRACE:
        ++depth;
        break;
      case MS_TOKEN_RIGHT_PAREN:
      case MS_TOKEN_RIGHT_BRACKET:
      case MS_TOKEN_RIGHT_BRACE:
        --depth;
        if (depth < 0) {
          complete = true;
        }
        break;
      default:
        break;
    }
    if (complete) {
      break;
    }
  }
  if (msDiagListCount(&diags) == 0 && depth >= 0 && !complete) {
    complete = depth == 0;
  }
  msLexerDestroy(&lexer);
  msDiagListDestroy(&diags);
  *outComplete = complete;
  return MS_OK;
}

static bool msReplIsWhitespace(const char* source, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    if (!isspace((unsigned char)source[i])) {
      return false;
    }
  }
  return true;
}

static MsResult msReplResolveHistoryPath(struct MsRepl* repl) {
  const char* path = repl->config.historyPath;
  if (path == NULL) {
    path = getenv("MSLANG_HISTORY");
  }
  if (path != NULL) {
    if (path[0] == '\0') {
      return MS_OK;
    }
    size_t len = strlen(path);
    if (len == SIZE_MAX) {
      return MS_ERROR_OOM;
    }
    char* copy = msAlloc(len + 1);
    if (copy == NULL) {
      return MS_ERROR_OOM;
    }
    memcpy(copy, path, len + 1);
    repl->historyPath = copy;
    return MS_OK;
  }

  const char* home = getenv("HOME");
  if (home == NULL) {
    home = getenv("USERPROFILE");
  }
  if (home == NULL) {
    return MS_OK;
  }
  static const char suffix[] = "/.mslang_history";
  size_t homeLen = strlen(home);
  size_t suffixLen = sizeof(suffix) - 1;
  if (homeLen > SIZE_MAX - suffixLen - 1) {
    return MS_ERROR_OOM;
  }
  size_t len = homeLen + suffixLen;
  char* copy = msAlloc(len + 1);
  if (copy == NULL) {
    return MS_ERROR_OOM;
  }
  memcpy(copy, home, homeLen);
  memcpy(copy + homeLen, suffix, suffixLen + 1);
  repl->historyPath = copy;
  return MS_OK;
}

static MsResult msReplHistoryReserve(struct MsRepl* repl, size_t needed) {
  if (needed <= repl->historyCap) {
    return MS_OK;
  }
  if (needed > SIZE_MAX / sizeof(*repl->history)) {
    return MS_ERROR_OOM;
  }
  size_t newCap = repl->historyCap == 0 ? 8 : repl->historyCap;
  if (newCap > repl->config.historyMax) {
    newCap = repl->config.historyMax;
  }
  while (newCap < needed) {
    if (newCap > SIZE_MAX / 2) {
      newCap = needed;
      break;
    }
    newCap *= 2;
    if (newCap > repl->config.historyMax) {
      newCap = repl->config.historyMax;
    }
  }
  if (newCap > SIZE_MAX / sizeof(*repl->history)) {
    return MS_ERROR_OOM;
  }
  char** history = msRealloc(repl->history, newCap * sizeof(*history));
  if (history == NULL) {
    return MS_ERROR_OOM;
  }
  repl->history = history;
  repl->historyCap = newCap;
  return MS_OK;
}

static MsResult msReplHistoryAppend(struct MsRepl* repl, const char* text, size_t len) {
  if (repl->config.historyMax == 0 || len == 0 || msReplIsWhitespace(text, len)) {
    return MS_OK;
  }
  if (repl->historyCount > 0) {
    const char* previous = repl->history[repl->historyCount - 1];
    if (strlen(previous) == len && memcmp(previous, text, len) == 0) {
      return MS_OK;
    }
  }
  if (len == SIZE_MAX) {
    return MS_ERROR_OOM;
  }
  if (repl->historyCount < repl->config.historyMax) {
    if (repl->historyCount == SIZE_MAX) {
      return MS_ERROR_OOM;
    }
    MsResult result = msReplHistoryReserve(repl, repl->historyCount + 1);
    if (result != MS_OK) {
      return result;
    }
  }
  char* copy = msAlloc(len + 1);
  if (copy == NULL) {
    return MS_ERROR_OOM;
  }
  memcpy(copy, text, len);
  copy[len] = '\0';

  while (repl->historyCount >= repl->config.historyMax) {
    msFree(repl->history[0]);
    memmove(repl->history, repl->history + 1, (repl->historyCount - 1) * sizeof(*repl->history));
    --repl->historyCount;
  }
  repl->history[repl->historyCount] = copy;
  ++repl->historyCount;
  return MS_OK;
}

static MsResult msReplHistoryAppendInput(struct MsRepl* repl, const char* text, size_t len) {
  if (len > 0 && text[len - 1] == '\n') {
    --len;
    if (len > 0 && text[len - 1] == '\r') {
      --len;
    }
  }
  return msReplHistoryAppend(repl, text, len);
}

static void msReplClearHistory(struct MsRepl* repl) {
  for (size_t i = 0; i < repl->historyCount; ++i) {
    msFree(repl->history[i]);
  }
  repl->historyCount = 0;
}

static void msReplClearBuffer(struct MsRepl* repl) {
  repl->bufferLen = 0;
  if (repl->buffer != NULL) {
    repl->buffer[0] = '\0';
  }
}

static size_t msReplDecodeHistoryLine(char* text, size_t len) {
  if (len > 0 && text[len - 1] == '\n') {
    --len;
    if (len > 0 && text[len - 1] == '\r') {
      --len;
    }
  }
  size_t read = 0;
  size_t written = 0;
  while (read < len) {
    if (text[read] == '\\' && read + 1 < len) {
      char decoded = '\0';
      switch (text[read + 1]) {
        case '\\': decoded = '\\'; break;
        case 'n': decoded = '\n'; break;
        case 'r': decoded = '\r'; break;
        default: break;
      }
      if (decoded != '\0') {
        text[written++] = decoded;
        read += 2;
        continue;
      }
    }
    text[written++] = text[read++];
  }
  text[written] = '\0';
  return written;
}

static MsResult msReplLoadHistoryLine(struct MsRepl* repl) {
  size_t len = msReplDecodeHistoryLine(repl->buffer, repl->bufferLen);
  return msReplHistoryAppend(repl, repl->buffer, len);
}

static MsResult msReplLoadHistory(struct MsRepl* repl) {
  if (repl->historyPath == NULL || repl->historyPath[0] == '\0') {
    return MS_OK;
  }
  FILE* file = fopen(repl->historyPath, "rb");
  if (file == NULL) {
    return MS_OK;
  }

  MsResult result = MS_OK;
  char chunk[4096];
  while (fgets(chunk, sizeof(chunk), file) != NULL) {
    result = msReplAppend(repl, chunk, strlen(chunk));
    if (result != MS_OK) {
      break;
    }
    if (strchr(chunk, '\n') != NULL) {
      result = msReplLoadHistoryLine(repl);
      msReplClearBuffer(repl);
      if (result != MS_OK) {
        break;
      }
    }
  }
  if (result == MS_OK && !ferror(file) && repl->bufferLen > 0) {
    result = msReplLoadHistoryLine(repl);
  }
  msReplClearBuffer(repl);
  fclose(file);
  if (result != MS_OK) {
    msReplClearHistory(repl);
  }
  return result;
}

static bool msReplWriteHistoryEntry(FILE* file, const char* text) {
  for (size_t i = 0; text[i] != '\0'; ++i) {
    const char* encoded = NULL;
    switch (text[i]) {
      case '\\': encoded = "\\\\"; break;
      case '\n': encoded = "\\n"; break;
      case '\r': encoded = "\\r"; break;
      default: break;
    }
    if (encoded != NULL) {
      if (fwrite(encoded, 1, 2, file) != 2) {
        return false;
      }
    } else if (fwrite(text + i, 1, 1, file) != 1) {
      return false;
    }
  }
  return fwrite("\n", 1, 1, file) == 1;
}

static void msReplSaveHistory(struct MsRepl* repl) {
  if (repl->historyPath == NULL || repl->historyPath[0] == '\0') {
    return;
  }
  FILE* file = fopen(repl->historyPath, "wb");
  if (file == NULL) {
    return;
  }
  for (size_t i = 0; i < repl->historyCount; ++i) {
    if (!msReplWriteHistoryEntry(file, repl->history[i])) {
      break;
    }
  }
  fclose(file);
}

static void msReplPrintError(MsState* L) {
  MsObject* error = msErrorGet(L);
  const char* message = error == NULL ? NULL : msAsCString(L, error);
  fprintf(stderr, "%s\n", message == NULL ? "mslang: evaluation failed" : message);
}

static MsResult msReplEval(struct MsRepl* repl) {
  return msEvalSourceWithFlags(repl->L, repl->buffer, repl->bufferLen, "<repl>", MS_COMPILE_REPL);
}

void msReplInit(struct MsRepl* repl, MsState* L, FILE* in, FILE* out,
    const struct MsReplConfig* config) {
  memset(repl, 0, sizeof(*repl));
  repl->L = L;
  repl->config = *config;
  repl->in = in;
  repl->out = out;
  repl->interactive = msPlatformIsTerminal(in) && msPlatformIsTerminal(out);
}

void msReplDestroy(struct MsRepl* repl) {
  msReplClearHistory(repl);
  msFree(repl->history);
  msFree(repl->historyPath);
  msFree(repl->buffer);
  memset(repl, 0, sizeof(*repl));
}

int msReplRun(struct MsRepl* repl) {
  MsResult result = MS_OK;
  if (!repl->historyLoaded) {
    if (repl->historyPath == NULL) {
      result = msReplResolveHistoryPath(repl);
    }
    if (result == MS_OK) {
      result = msReplLoadHistory(repl);
    }
    if (result != MS_OK) {
      return msReplOom();
    }
    repl->historyLoaded = true;
  }

  while (true) {
    if (repl->interactive) {
      const char* prompt = repl->bufferLen == 0 ? repl->config.prompt : repl->config.contPrompt;
      fputs(prompt, repl->out);
      fflush(repl->out);
    }

    bool eof = false;
    int readResult = msReplReadLine(repl, &eof);
    if (readResult == MS_REPL_EXIT_OOM) {
      return msReplOom();
    }
    if (readResult != MS_REPL_EXIT_OK) {
      return readResult;
    }
    result = MS_OK;
    if (repl->bufferLen == 0) {
      if (eof) {
        break;
      }
      continue;
    }

    bool complete = true;
    if (!eof) {
      result = msReplInputComplete(repl->buffer, repl->bufferLen, &complete);
      if (result == MS_ERROR_OOM) {
        return msReplOom();
      }
    }
    if (!complete) {
      continue;
    }

    if (!msReplIsWhitespace(repl->buffer, repl->bufferLen)) {
      result = msReplHistoryAppendInput(repl, repl->buffer, repl->bufferLen);
      if (result == MS_OK) {
        result = msReplEval(repl);
      }
      if (result == MS_ERROR_OOM) {
        return msReplOom();
      }
      if (result != MS_OK) {
        msReplPrintError(repl->L);
      }
    }
    msReplClearBuffer(repl);
    if (eof) {
      break;
    }
  }
  msReplSaveHistory(repl);
  return MS_REPL_EXIT_OK;
}
