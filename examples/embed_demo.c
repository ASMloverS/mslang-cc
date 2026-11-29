#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include <mslang/mslang.h>

#define MS_EMBED_STRINGIFY_IMPL(x) #x
#define MS_EMBED_STRINGIFY(x) MS_EMBED_STRINGIFY_IMPL(x)

static const char msCompileTimeVersion[] =
    MS_EMBED_STRINGIFY(MS_VERSION_MAJOR) "." MS_EMBED_STRINGIFY(MS_VERSION_MINOR) "." MS_EMBED_STRINGIFY(
        MS_VERSION_PATCH);

static const char msEmbeddedSource[] =
    "func fib(n) {\n"
    "    if n < 2 {\n"
    "        return n\n"
    "    }\n"
    "    return fib(n - 1) + fib(n - 2)\n"
    "}\n"
    "\n"
    "greeting := \"greeting\"\n";

static const MsMethodDef msEmbeddedMethods[] = {
  {NULL, NULL, NULL},
};

static const MsModuleDef msEmbeddedModule = {
  "embed_empty", "empty module for embed demo", msEmbeddedMethods,
};

static int msEmbedFail(MsState* L, const char* step) {
  fprintf(stderr, "embed demo FAIL: %s\n", step);
  msCloseState(L);
  return 1;
}

static bool msCallFib(MsState* L, int64_t input, int64_t* output) {
  MsObject* fib = msGetGlobal(L, "fib");
  if (fib == NULL || msTypeOf(fib) != MS_TYPE_FUNCTION) {
    return false;
  }
  msRootPush(L, fib);
  if (msErrorOccurred(L)) {
    return false;
  }

  MsObject* arg = msNewInt(L, input);
  if (arg == NULL) {
    msRootPop(L);
    return false;
  }
  msRootPush(L, arg);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    return false;
  }

  MsObject* result = msCallObject(L, fib, 1, &arg);
  if (result == NULL) {
    msRootPop(L);
    msRootPop(L);
    return false;
  }
  msRootPush(L, result);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    msRootPop(L);
    return false;
  }

  int64_t value = msAsInt(L, result);
  bool ok = !msErrorOccurred(L);
  if (ok) {
    *output = value;
  }
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  return ok;
}

int main(int argc, char** argv) {
  if (argc > 2) {
    return msEmbedFail(NULL, "argument count");
  }
  const char* runtimeVersion = msVersionString();
  if (runtimeVersion == NULL || strcmp(runtimeVersion, msCompileTimeVersion) != 0) {
    return msEmbedFail(NULL, "version check");
  }

  MsState* L = msNewState();
  if (L == NULL) {
    return msEmbedFail(NULL, "create state");
  }
  if (msRegisterModule(L, &msEmbeddedModule) != MS_OK) {
    return msEmbedFail(L, "register empty module");
  }
  MsResult moduleResult = msRegisterModule(L, &msEmbeddedModule);
  if (moduleResult != MS_ERROR_RUNTIME || !msErrorOccurred(L)) {
    return msEmbedFail(L, "reject duplicate module");
  }
  msErrorClear(L);
  if (msErrorOccurred(L)) {
    return msEmbedFail(L, "clear duplicate module error");
  }
  if (msEvalString(L, "import \"fmt\"\nassert(fmt.sprintf(\"%d\", 7) == \"7\")\n") != MS_OK) {
    return msEmbedFail(L, "verify fmt after duplicate registration");
  }
  if (printf("mslang %s\n", runtimeVersion) < 0) {
    return msEmbedFail(L, "print version");
  }

  MsResult evalResult = argc == 2 ? msEvalFile(L, argv[1]) : msEvalStringAs(L, msEmbeddedSource, "embed_demo.ms");
  if (evalResult != MS_OK) {
    return msEmbedFail(L, "evaluate source");
  }

  int64_t fibResult = 0;
  if (!msCallFib(L, 30, &fibResult)) {
    return msEmbedFail(L, "call fib(30)");
  }
  if (fibResult != 832040) {
    return msEmbedFail(L, "verify fib(30)");
  }
  if (printf("fib(30) = %" PRId64 "\n", fibResult) < 0) {
    return msEmbedFail(L, "print fib(30)");
  }

  MsObject* greeting = msGetGlobal(L, "greeting");
  if (greeting == NULL || msTypeOf(greeting) != MS_TYPE_STR) {
    return msEmbedFail(L, "get greeting");
  }
  msRootPush(L, greeting);
  if (msErrorOccurred(L)) {
    return msEmbedFail(L, "root greeting");
  }
  const char* greetingText = msAsCString(L, greeting);
  if (greetingText == NULL || msErrorOccurred(L)) {
    msRootPop(L);
    return msEmbedFail(L, "convert greeting");
  }
  if (printf("%s\n", greetingText) < 0) {
    msRootPop(L);
    return msEmbedFail(L, "print greeting");
  }
  msRootPop(L);

  MsObject* list = msNewList(L, 1);
  if (list == NULL) {
    return msEmbedFail(L, "create list");
  }
  msRootPush(L, list);
  if (msErrorOccurred(L)) {
    return msEmbedFail(L, "root list");
  }
  MsObject* one = msNewInt(L, 1);
  if (one == NULL) {
    msRootPop(L);
    return msEmbedFail(L, "create list item");
  }
  msRootPush(L, one);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    return msEmbedFail(L, "root list item");
  }
  msListAppend(L, list, one);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    msRootPop(L);
    return msEmbedFail(L, "append list item");
  }
  msRootPop(L);
  msSetGlobal(L, "xs", list);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    return msEmbedFail(L, "publish xs");
  }
  msRootPop(L);
  if (msEvalString(L, "assert(xs[0] == 1)\n") != MS_OK) {
    return msEmbedFail(L, "verify xs");
  }

  greeting = msGetGlobal(L, "greeting");
  if (greeting == NULL) {
    return msEmbedFail(L, "get noncallable greeting");
  }
  msRootPush(L, greeting);
  if (msErrorOccurred(L)) {
    return msEmbedFail(L, "root noncallable greeting");
  }
  MsObject* callResult = msCallObject(L, greeting, 0, NULL);
  if (callResult != NULL || !msErrorOccurred(L)) {
    msRootPop(L);
    return msEmbedFail(L, "reject noncallable greeting");
  }
  MsObject* error = msErrorGet(L);
  if (error == NULL) {
    msRootPop(L);
    return msEmbedFail(L, "retrieve greeting error");
  }
  msRootPush(L, error);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    return msEmbedFail(L, "root greeting error");
  }
  const char* errorText = msAsCString(L, error);
  if (errorText == NULL || msErrorOccurred(L) || strcmp(errorText, "TypeError: 'str' object is not callable") != 0) {
    msRootPop(L);
    msRootPop(L);
    return msEmbedFail(L, "convert greeting error");
  }
  if (printf("%s\n", errorText) < 0) {
    msRootPop(L);
    msRootPop(L);
    return msEmbedFail(L, "print greeting error");
  }
  msErrorClear(L);
  if (msErrorOccurred(L)) {
    msRootPop(L);
    msRootPop(L);
    return msEmbedFail(L, "clear greeting error");
  }
  msRootPop(L);
  msRootPop(L);

  msGCCollect(L);
  if (msErrorOccurred(L)) {
    return msEmbedFail(L, "collect garbage");
  }
  if (!msCallFib(L, 10, &fibResult)) {
    return msEmbedFail(L, "call fib(10)");
  }
  if (fibResult != 55) {
    return msEmbedFail(L, "verify fib(10)");
  }
  if (printf("fib(10) = %" PRId64 "\n", fibResult) < 0) {
    return msEmbedFail(L, "print fib(10)");
  }

  msCloseState(L);
  if (puts("embed demo ok") == EOF) {
    return msEmbedFail(NULL, "print success");
  }
  if (puts("module api ok") == EOF) {
    return msEmbedFail(NULL, "print module api success");
  }
  return 0;
}
