#include <mslang/gc.h>

#include "gc/ms_gc.h"

void msRootPush(MsState* L, MsObject* obj) {
  if (L != NULL) {
    (void)msGcRootPush(L, obj);
  }
}

void msRootPop(MsState* L) {
  if (L != NULL) {
    msGcRootPop(L);
  }
}

void msGCDisable(MsState* L) {
  if (L != NULL) {
    msGcDisable(L);
  }
}

void msGCEnable(MsState* L) {
  if (L != NULL) {
    msGcEnable(L);
  }
}

void msGCCollect(MsState* L) {
  if (L != NULL) {
    (void)msGcCollect(L);
  }
}
