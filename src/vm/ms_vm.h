#ifndef MSLANG_SRC_VM_MS_VM_H_
#define MSLANG_SRC_VM_MS_VM_H_

#include <mslang/error.h>

#include "object/ms_exception.h"
#include "vm/ms_function.h"
#include "vm/ms_proto.h"
#include "vm/ms_upvalue.h"

typedef struct MsState MsState;
struct MsModule;

#define MS_VM_STACK_INIT_CAP 64
#define MS_VM_STACK_MAX_CAP (1 << 20)
#define MS_VM_FRAMES_INIT_CAP 8
#define MS_VM_FRAMES_MAX 1000

struct MsCallFrame {
  struct MsFunction* function;
  struct MsProto* proto;
  struct MsModule* module;
  int pc;
  int baseIndex;
  struct MsUpvalue** upvalues;
  int upvalueCount;
};

struct MsCoroutine {
  struct MsCallFrame* frames;
  int frameCount;
  int framesCap;
  struct MsObject** stack;
  int stackTop;
  int stackCap;
  struct MsObject** scratch;
  int scratchLen;
  int scratchCap;
  struct MsUpvalue* openUpvalues;
};

void msCoroutineInit(struct MsCoroutine* co);
void msCoroutineDestroy(struct MsCoroutine* co);
// Raw Proto calls require full ordinary arity and do not synthesize function-object defaults.
MsResult msVmPushFrame(MsState* L, struct MsCoroutine* co, struct MsProto* proto,
    int argc, struct MsObject** argv);
MsResult msVmRun(MsState* L, struct MsCoroutine* co, int stopAt);
MsResult msVmRootPush(MsState* L, struct MsObject* value);
void msVmRootPop(MsState* L);
MsResult msVmRaise(MsState* L, struct MsCoroutine* co, struct MsObject* value);
MsResult msVmRaiseFmt(MsState* L, struct MsCoroutine* co, MsExceptionId id, const char* fmt, ...);
MsResult msVmCallObject(MsState* L, struct MsCoroutine* co, struct MsObject* callable,
    const struct MsCallArgs* args, struct MsObject** out);
struct MsObject* msVmBinaryOp(MsState* L, MsOpCode op, struct MsObject* lhs, struct MsObject* rhs);
// Raw Proto calls require full ordinary arity and do not synthesize function-object defaults.
MsResult msCallProto(MsState* L, struct MsCoroutine* co, struct MsProto* proto,
    int argc, struct MsObject** argv, struct MsObject** out);
MsResult msCallProtoInModule(MsState* L, struct MsCoroutine* co, struct MsModule* module,
    struct MsProto* proto, int argc, struct MsObject** argv, struct MsObject** out);

#endif  // MSLANG_SRC_VM_MS_VM_H_
