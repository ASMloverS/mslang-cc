#ifndef MSLANG_SRC_CLI_MS_REPL_H_
#define MSLANG_SRC_CLI_MS_REPL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

#include <mslang/state.h>

struct MsReplConfig {
  const char* prompt;
  const char* contPrompt;
  size_t historyMax;
  const char* historyPath;
};

struct MsRepl {
  MsState* L;
  struct MsReplConfig config;
  FILE* in;
  FILE* out;
  bool interactive;
  char** history;
  size_t historyCount;
  size_t historyCap;
  char* historyPath;
  bool historyLoaded;
  char* buffer;
  size_t bufferLen;
  size_t bufferCap;
};

void msReplInit(struct MsRepl* repl, MsState* L, FILE* in, FILE* out,
    const struct MsReplConfig* config);
void msReplDestroy(struct MsRepl* repl);
int msReplRun(struct MsRepl* repl);

#endif  // MSLANG_SRC_CLI_MS_REPL_H_
