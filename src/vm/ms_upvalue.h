#ifndef MSLANG_SRC_VM_MS_UPVALUE_H_
#define MSLANG_SRC_VM_MS_UPVALUE_H_

#include <stdint.h>

#include <mslang/state.h>

struct MsCoroutine;

struct MsUpvalue {
  struct MsObject** location;
  struct MsObject* closed;
  struct MsUpvalue* next;
  int refcount;
};

struct MsUpvalueDesc {
  uint8_t inStack;
  uint16_t index;
};

struct MsUpvalue* msUpvalueCapture(MsState* L, struct MsCoroutine* co, struct MsObject** slot);
void msUpvalueClose(struct MsCoroutine* co, struct MsObject** level);
struct MsUpvalue* msUpvalueRef(struct MsUpvalue* uv);
void msUpvalueUnref(struct MsUpvalue* uv);
void msUpvalueFixStack(struct MsCoroutine* co, struct MsObject** oldStack);

#endif  // MSLANG_SRC_VM_MS_UPVALUE_H_
