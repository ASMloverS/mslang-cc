#include "cli/ms_repl.h"

#include <ctype.h>
#include <stdint.h>
#include <string.h>

#include <mslang/error.h>
#include <mslang/object.h>

#include "compiler/ms_compiler.h"
#include "core/ms_diag.h"
#include "core/ms_memory.h"
#include "lexer/ms_lexer.h"
#include "platform/ms_terminal.h"

MsResult msEvalSourceWithFlags(MsState* L, const char* source, size_t sourceLen,
    const char* chunkName, uint32_t flags);

enum {
  MS_REPL_EXIT_OK = 0,
  MS_REPL_EXIT_OOM = 3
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

static MsResult msReplReadLine(struct MsRepl* repl, bool* outEof) {
  char chunk[4096];
  *outEof = false;
  while (fgets(chunk, sizeof(chunk), repl->in) != NULL) {
    size_t len = strlen(chunk);
    MsResult result = msReplAppend(repl, chunk, len);
    if (result != MS_OK) {
      return result;
    }
    if (strchr(chunk, '\n') != NULL) {
      return MS_OK;
    }
    if (feof(repl->in)) {
      *outEof = true;
      return MS_OK;
    }
  }
  *outEof = true;
  return MS_OK;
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

static void msReplPrintError(MsState* L) {
  MsObject* error = msErrorGet(L);
  const char* message = error == NULL ? NULL : msAsCString(L, error);
  fprintf(stderr, "%s\n", message == NULL ? "mslang: evaluation failed" : message);
}

static MsResult msReplEval(struct MsRepl* repl) {
  const char* source = repl->buffer;
  size_t len = repl->bufferLen;
  MsResult result = msEvalSourceWithFlags(repl->L, source, len, "<repl>", MS_COMPILE_REPL);
  if (result != MS_ERROR_SYNTAX) {
    return result;
  }
  if (len > SIZE_MAX - 3) {
    return MS_ERROR_OOM;
  }

  size_t first = 0;
  while (first < len && isspace((unsigned char)source[first])) {
    ++first;
  }
  size_t last = len;
  while (last > first && isspace((unsigned char)source[last - 1])) {
    --last;
  }
  if (first == last || source[first] != '{' || source[last - 1] != '}') {
    return result;
  }
  char* wrapped = msAlloc(len + 3);
  if (wrapped == NULL) {
    return MS_ERROR_OOM;
  }
  wrapped[0] = '(';
  memcpy(wrapped + 1, source, last);
  wrapped[last + 1] = ')';
  memcpy(wrapped + last + 2, source + last, len - last);
  wrapped[len + 2] = '\0';
  result = msEvalSourceWithFlags(repl->L, wrapped, len + 2, "<repl>", MS_COMPILE_REPL);
  msFree(wrapped);
  return result;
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
  for (size_t i = 0; i < repl->historyCount; ++i) {
    msFree(repl->history[i]);
  }
  msFree(repl->history);
  msFree(repl->buffer);
  memset(repl, 0, sizeof(*repl));
}

int msReplRun(struct MsRepl* repl) {
  while (true) {
    if (repl->interactive) {
      const char* prompt = repl->bufferLen == 0 ? repl->config.prompt : repl->config.contPrompt;
      fputs(prompt, repl->out);
      fflush(repl->out);
    }

    bool eof = false;
    MsResult result = msReplReadLine(repl, &eof);
    if (result == MS_ERROR_OOM) {
      return msReplOom();
    }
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
      if (repl->buffer[repl->bufferLen - 1] == '\n') {
        repl->buffer[repl->bufferLen - 1] = ' ';
      }
      continue;
    }

    if (!msReplIsWhitespace(repl->buffer, repl->bufferLen)) {
      result = msReplEval(repl);
      if (result == MS_ERROR_OOM) {
        return msReplOom();
      }
      if (result != MS_OK) {
        msReplPrintError(repl->L);
      }
    }
    repl->bufferLen = 0;
    repl->buffer[0] = '\0';
    if (eof) {
      break;
    }
  }
  return MS_REPL_EXIT_OK;
}
