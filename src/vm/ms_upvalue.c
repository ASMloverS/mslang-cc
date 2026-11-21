#include "vm/ms_upvalue.h"

#include <stddef.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "vm/ms_vm.h"

struct MsUpvalue* msUpvalueCapture(MsState* L, struct MsCoroutine* co, struct MsObject** slot) {
  MS_ASSERT(co != NULL);
  MS_ASSERT(slot != NULL);
  MS_UNUSED(L);
  struct MsUpvalue** link = &co->openUpvalues;
  while (*link != NULL && (*link)->location > slot) {
    link = &(*link)->next;
  }
  if (*link != NULL && (*link)->location == slot) {
    return msUpvalueRef(*link);
  }
  struct MsUpvalue* uv = msAlloc(sizeof(*uv));
  if (uv == NULL) {
    return NULL;
  }
  uv->location = slot;
  uv->closed = NULL;
  uv->next = *link;
  // The open list keeps one reference until msUpvalueClose removes the node.
  uv->refcount = 2;
  *link = uv;
  return uv;
}

void msUpvalueClose(struct MsCoroutine* co, struct MsObject** level) {
  MS_ASSERT(co != NULL);
  MS_ASSERT(level != NULL || co->openUpvalues == NULL);
  while (co->openUpvalues != NULL && co->openUpvalues->location >= level) {
    struct MsUpvalue* uv = co->openUpvalues;
    co->openUpvalues = uv->next;
    uv->closed = *uv->location;
    uv->location = &uv->closed;
    uv->next = NULL;
    msUpvalueUnref(uv);
  }
}

struct MsUpvalue* msUpvalueRef(struct MsUpvalue* uv) {
  MS_ASSERT(uv != NULL);
  MS_ASSERT(uv->refcount > 0);
  ++uv->refcount;
  return uv;
}

void msUpvalueUnref(struct MsUpvalue* uv) {
  MS_ASSERT(uv != NULL);
  MS_ASSERT(uv->refcount > 0);
  --uv->refcount;
  if (uv->refcount == 0) {
    MS_ASSERT(uv->location == &uv->closed);
    msFree(uv);
  }
}

void msUpvalueFixStack(struct MsCoroutine* co, struct MsObject** oldStack) {
  MS_ASSERT(co != NULL);
  MS_ASSERT(oldStack != NULL || co->openUpvalues == NULL);
  for (struct MsUpvalue* uv = co->openUpvalues; uv != NULL; uv = uv->next) {
    uv->location = co->stack + (uv->location - oldStack);
  }
}
