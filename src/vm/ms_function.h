#ifndef MSLANG_SRC_VM_MS_FUNCTION_H_
#define MSLANG_SRC_VM_MS_FUNCTION_H_

#include <stdbool.h>

#include <mslang/module.h>
#include <mslang/state.h>

#include "object/ms_object.h"

struct MsClass;

struct MsFunction {
  struct MsObjectHeader header;
  struct MsProto* proto;
  struct MsModule* module;
  struct MsClass* homeClass;
  struct MsUpvalue** upvalues;
  int upvalueCount;
  struct MsObject** defaults;
  int defaultsLen;
};

struct MsCFunctionObject {
  struct MsObjectHeader header;
  struct MsString* name;
  MsCFunction func;
};

struct MsCallArgs {
  struct MsObject** pos;
  int posLen;
  struct MsString** kwNames;
  struct MsObject** kwValues;
  int kwLen;
};

struct MsObject* msNewFunction(MsState* L, struct MsProto* proto);
struct MsObject* msNewCFunction(MsState* L, struct MsString* name, MsCFunction func);
struct MsProto* msFunctionProto(const struct MsObject* fn);
MsCFunction msAsCFunction(const struct MsObject* fn);
// Transfers ownership of the defaults array to fn; heap objects remain borrowed.
void msFunctionAttachDefaults(struct MsFunction* fn, struct MsObject** defaults, int defaultsLen);
void msFunctionAttachUpvalues(struct MsFunction* fn, struct MsUpvalue** upvalues, int upvalueCount);
MsResult msFunctionBindArgs(MsState* L, struct MsFunction* fn,
    const struct MsCallArgs* args, struct MsObject** slots);
bool msFunctionIsCallable(const struct MsObject* obj);
void msFunctionReleaseStorage(struct MsFunction* fn);

#endif  // MSLANG_SRC_VM_MS_FUNCTION_H_
