#ifndef MSLANG_SRC_VM_MS_STATE_INTERNAL_H_
#define MSLANG_SRC_VM_MS_STATE_INTERNAL_H_

#include <stdarg.h>
#include <stdint.h>

#include <mslang/error.h>
#include <mslang/state.h>

#include "object/ms_exception.h"
#include "object/ms_object.h"
#include "object/ms_string.h"
#include "vm/ms_vm.h"

struct MsGlobalEntry {
  struct MsString* name;
  struct MsObject* value;
};

struct MsState {
  struct MsHeap heap;
  struct MsGc gc;
  struct MsCoroutine main;
  struct MsGlobalEntry* globals;
  int globalsLen;
  int globalsCap;
  struct MsObject* modules;
  struct MsObject* mainModule;
  struct MsObject* cTypes;
  struct MsObject* error;
  struct MsString* initName;
  struct MsString* magicNames[MS_MAGIC_COUNT];
  struct MsObject* listMethods[4];
  struct MsObject* dictMethods[6];
  struct MsObject* stringMethods[11];
  struct MsObject* iteratorMethods[1];
  struct MsClass* exceptionTypes[MS_EXC_COUNT];
  MsResult errorResult;
  int64_t cKeywordCount;
};

MsResult msEvalSource(MsState* L, const char* source, size_t sourceLen, const char* chunkName);
MS_API MsResult msEvalSourceWithFlags(MsState* L, const char* source, size_t sourceLen,
    const char* chunkName, uint32_t flags);
struct MsObject* msStateGetGlobal(MsState* L, const struct MsString* name);
MsResult msStateSetGlobal(MsState* L, const struct MsString* name, struct MsObject* value);
const char* msStateErrorMessage(const MsState* L);
MsResult msStateErrorResult(const MsState* L);
void msStateClearError(MsState* L);
void msStateSetOom(MsState* L);
void msStateSetError(MsState* L, MsResult result, const char* message, size_t messageLen);
bool msStateAddSize(size_t left, size_t right, size_t* out);
void msStateRaiseV(MsState* L, const char* prefix, const char* suffix, const char* fmt, va_list args);
void msRaiseAssertionError(MsState* L, const char* fmt, ...);
struct MsObject* msNewNil(MsState* L);
struct MsObject* msNewBool(MsState* L, bool value);
struct MsObject* msNewInt(MsState* L, int64_t value);
struct MsObject* msNewFloat(MsState* L, double value);
struct MsObject* msNewStringN(MsState* L, const char* data, size_t len);

#endif  // MSLANG_SRC_VM_MS_STATE_INTERNAL_H_
