#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <mslang/container.h>
#include <mslang/error.h>
#include <mslang/gc.h>
#include <mslang/object.h>
#include <mslang/state.h>
#include <mslang/version.h>

#include "cli/ms_repl.h"

enum {
  MS_EXIT_OK = 0,
  MS_EXIT_RUNTIME = 1,
  MS_EXIT_SYNTAX = 2,
  MS_EXIT_OOM = 3,
  MS_EXIT_USAGE = 64,
  MS_EXIT_IO = 74
};

typedef enum {
  MS_CLI_REPL,
  MS_CLI_SCRIPT,
  MS_CLI_EVAL,
  MS_CLI_VERSION,
  MS_CLI_HELP
} MsCliMode;

struct MsCliOptions {
  MsCliMode mode;
  const char* source;
  int argsIndex;
  int argsCount;
};

static void printUsage(FILE* stream) {
  fprintf(stream, "usage: mslang [-e <snippet> [args...] | <script.ms> [args...]]\n"
      "       mslang [--version | --help]\n");
}

static int cliParseOptions(int argc, char** argv, struct MsCliOptions* options) {
  *options = (struct MsCliOptions){
      .mode = MS_CLI_REPL,
      .source = "",
      .argsIndex = argc,
      .argsCount = 0,
  };
  if (argc <= 1) {
    return 0;
  }
  if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "--help") == 0) {
    if (argc != 2) {
      return -1;
    }
    options->mode = strcmp(argv[1], "--version") == 0 ? MS_CLI_VERSION : MS_CLI_HELP;
    return 0;
  }
  if (strcmp(argv[1], "-e") == 0) {
    if (argc < 3) {
      return -1;
    }
    options->mode = MS_CLI_EVAL;
    options->source = argv[2];
    options->argsIndex = 3;
    options->argsCount = argc - 3;
    return 0;
  }
  if (strcmp(argv[1], "test") == 0) {
    fprintf(stderr, "mslang: 'test' is not supported yet\n");
    return -1;
  }
  if (argv[1][0] == '-') {
    return -1;
  }
  options->mode = MS_CLI_SCRIPT;
  options->source = argv[1];
  options->argsIndex = 2;
  options->argsCount = argc - 2;
  return 0;
}

static int resultExitCode(MsResult result) {
  switch (result) {
    case MS_OK: return MS_EXIT_OK;
    case MS_ERROR_RUNTIME: return MS_EXIT_RUNTIME;
    case MS_ERROR_SYNTAX: return MS_EXIT_SYNTAX;
    case MS_ERROR_OOM: return MS_EXIT_OOM;
    default: return MS_EXIT_RUNTIME;
  }
}

static void cliPrintError(MsState* L) {
  MsObject* error = msErrorGet(L);
  const char* message = error == NULL ? NULL : msAsCString(L, error);
  fprintf(stderr, "%s\n", message == NULL ? "mslang: evaluation failed" : message);
}

static MsResult cliSetOsArgs(MsState* L, const struct MsCliOptions* options, char** argv) {
  int rootCount = 0;
  MsResult result = MS_ERROR_OOM;
  MsObject* args = msNewList(L, options->argsCount + 1);
  if (args == NULL) {
    return result;
  }
  msRootPush(L, args);
  if (msErrorOccurred(L)) {
    goto cleanup;
  }
  ++rootCount;

  const char* arg0 = options->mode == MS_CLI_EVAL ? "-e" : options->source;
  for (int i = 0; i < options->argsCount + 1; ++i) {
    const char* text = i == 0 ? arg0 : argv[options->argsIndex + i - 1];
    MsObject* string = msNewString(L, text);
    if (string == NULL) {
      goto cleanup;
    }
    msRootPush(L, string);
    if (msErrorOccurred(L)) {
      goto cleanup;
    }
    ++rootCount;
    msListAppend(L, args, string);
    msRootPop(L);
    --rootCount;
    if (msErrorOccurred(L)) {
      goto cleanup;
    }
  }

  MsObject* dict = msNewDict(L);
  if (dict == NULL) {
    goto cleanup;
  }
  msRootPush(L, dict);
  if (msErrorOccurred(L)) {
    goto cleanup;
  }
  ++rootCount;

  MsObject* key = msNewString(L, "args");
  if (key == NULL) {
    goto cleanup;
  }
  msRootPush(L, key);
  if (msErrorOccurred(L)) {
    goto cleanup;
  }
  ++rootCount;
  msDictSet(L, dict, key, args);
  msRootPop(L);
  --rootCount;
  if (msErrorOccurred(L)) {
    goto cleanup;
  }

  msSetGlobal(L, "os", dict);
  if (msErrorOccurred(L)) {
    goto cleanup;
  }
  result = MS_OK;

cleanup:
  while (rootCount > 0) {
    msRootPop(L);
    --rootCount;
  }
  return result;
}

int main(int argc, char** argv) {
  struct MsCliOptions options;
  if (cliParseOptions(argc, argv, &options) != 0) {
    printUsage(stderr);
    return MS_EXIT_USAGE;
  }
  if (options.mode == MS_CLI_VERSION) {
    printf("mslang %s\n", msVersionString());
    return MS_EXIT_OK;
  }
  if (options.mode == MS_CLI_HELP) {
    printUsage(stdout);
    return MS_EXIT_OK;
  }
  if (options.mode == MS_CLI_SCRIPT) {
    FILE* file = fopen(options.source, "rb");
    if (file == NULL) {
      fprintf(stderr, "mslang: %s: I/O error (errno %d)\n", options.source, errno);
      return MS_EXIT_IO;
    }
    fclose(file);
  }

  MsState* L = msNewState();
  if (L == NULL) {
    fprintf(stderr, "mslang: out of memory\n");
    return MS_EXIT_OOM;
  }
  MsResult result = cliSetOsArgs(L, &options, argv);
  if (result == MS_OK && options.mode == MS_CLI_REPL) {
    struct MsReplConfig config = {
        .prompt = ">>> ",
        .contPrompt = "... ",
        .historyMax = 1000,
        .historyPath = NULL,
    };
    struct MsRepl repl;
    msReplInit(&repl, L, stdin, stdout, &config);
    int exitCode = msReplRun(&repl);
    msReplDestroy(&repl);
    msCloseState(L);
    return exitCode;
  }
  if (result == MS_OK) {
    result = options.mode == MS_CLI_EVAL
        ? msEvalStringAs(L, options.source, "<command-line>")
        : msEvalFile(L, options.source);
  }
  if (result != MS_OK) {
    cliPrintError(L);
  }
  msCloseState(L);
  return resultExitCode(result);
}
