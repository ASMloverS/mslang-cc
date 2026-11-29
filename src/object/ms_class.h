#ifndef MSLANG_SRC_OBJECT_MS_CLASS_H_
#define MSLANG_SRC_OBJECT_MS_CLASS_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_object.h"

struct MsNameEntry {
  struct MsString* key;
  struct MsObject* value;
  uint32_t hash;
};

struct MsNameTable {
  struct MsNameEntry* entries;
  int64_t mask;
  int64_t used;
  int64_t fill;
};

struct MsClass {
  struct MsType type;
  struct MsNameTable methods;
  struct MsNameTable statics;
  uint32_t methodVersion;
  struct MsClass** subclasses;
  int subclassCount;
  int subclassCap;
};

struct MsInstance {
  struct MsObjectHeader header;
  struct MsClass* klass;
  struct MsNameTable attrs;
};

struct MsBoundMethod {
  struct MsObjectHeader header;
  struct MsObject* receiver;
  struct MsObject* callable;
};

typedef void (*MsClassChildVisitor)(struct MsObject* child, void* context);

void msNameTableInit(struct MsNameTable* table);
void msNameTableDestroy(MsState* L, struct MsNameTable* table);
struct MsObject* msNameTableGet(const struct MsNameTable* table, const struct MsString* key);
MsResult msNameTableSet(MsState* L, struct MsNameTable* table, struct MsString* key, struct MsObject* value);
bool msNameTableDelete(struct MsNameTable* table, const struct MsString* key);

struct MsObject* msNewClass(MsState* L, struct MsString* name);
MsResult msClassAddMethod(MsState* L, struct MsClass* klass, struct MsString* name, struct MsObject* fn);
MsResult msClassAddStatic(MsState* L, struct MsClass* klass, struct MsString* name, struct MsObject* fn);
struct MsObject* msClassFindMethod(struct MsClass* klass, const struct MsString* name);
struct MsObject* msClassFindStatic(struct MsClass* klass, const struct MsString* name);
MsResult msClassSetBase(MsState* L, struct MsClass* klass, struct MsType* base);
void msClassNoteMethodChanged(struct MsClass* klass);
bool msClassIsSubclass(const struct MsObject* derived, const struct MsObject* base);
struct MsObject* msNewInstance(MsState* L, struct MsClass* klass);
struct MsObject* msNewBoundMethod(MsState* L, struct MsObject* receiver, struct MsObject* callable);
bool msClassIsUserDefined(MsState* L, const struct MsObject* obj);
struct MsObject* msObjGetAttr(MsState* L, struct MsObject* obj, struct MsString* name);
MsResult msObjSetAttr(MsState* L, struct MsObject* obj, struct MsString* name, struct MsObject* value);
MsResult msObjDelAttr(MsState* L, struct MsObject* obj, struct MsString* name);
bool msObjHasAttr(MsState* L, struct MsObject* obj, struct MsString* name);
struct MsObject* msObjLoadMethod(MsState* L, struct MsObject* obj, struct MsString* name,
    struct MsObject** receiver);
void msClassVisitChildren(MsState* L, struct MsObject* obj, MsClassChildVisitor visitor, void* context);
void msClassReleaseStorage(struct MsClass* klass);
void msInstanceReleaseStorage(struct MsInstance* instance);

#endif  // MSLANG_SRC_OBJECT_MS_CLASS_H_
