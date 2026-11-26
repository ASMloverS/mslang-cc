#ifndef MSLANG_SRC_OBJECT_MS_CTYPE_H_
#define MSLANG_SRC_OBJECT_MS_CTYPE_H_

#include <stdbool.h>

#include <mslang/ctype.h>

#include "object/ms_object.h"

struct MsCType {
  struct MsObjectHeader header;
  struct MsString* name;
  size_t instanceSize;
  MsCFunction init;
  void (*finalize)(struct MsObject* obj);
  struct MsObject* (*toString)(MsState* L, struct MsObject* obj);
  struct MsDict* methods;
};

struct MsCInstance {
  struct MsObjectHeader header;
};

struct MsCType* msCTypeFromObject(MsState* L, const struct MsObject* obj);
struct MsCType* msCTypeFromInstance(const struct MsObject* instance);
struct MsCType* msCTypeFind(MsState* L, const char* name);
struct MsObject* msNewCInstance(MsState* L, struct MsCType* type);
size_t msCInstanceDataOffset(void);
struct MsObject* msCTypeMethod(MsState* L, struct MsCType* type, const struct MsString* name);

#endif  // MSLANG_SRC_OBJECT_MS_CTYPE_H_
