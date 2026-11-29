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

typedef enum {
  MS_MAGIC_INIT, MS_MAGIC_STR, MS_MAGIC_REPR, MS_MAGIC_BOOL, MS_MAGIC_INT, MS_MAGIC_FLOAT,
  MS_MAGIC_LEN, MS_MAGIC_ITER, MS_MAGIC_NEXT,
  MS_MAGIC_GETITEM, MS_MAGIC_SETITEM, MS_MAGIC_DELITEM, MS_MAGIC_CONTAINS,
  MS_MAGIC_EQ, MS_MAGIC_NE, MS_MAGIC_LT, MS_MAGIC_LE, MS_MAGIC_GT, MS_MAGIC_GE, MS_MAGIC_HASH,
  MS_MAGIC_ADD, MS_MAGIC_SUB, MS_MAGIC_MUL, MS_MAGIC_TRUEDIV, MS_MAGIC_FLOORDIV, MS_MAGIC_MOD,
  MS_MAGIC_POW, MS_MAGIC_NEG, MS_MAGIC_POS,
  MS_MAGIC_AND, MS_MAGIC_OR, MS_MAGIC_XOR, MS_MAGIC_INVERT, MS_MAGIC_LSHIFT, MS_MAGIC_RSHIFT,
  MS_MAGIC_CALL, MS_MAGIC_ENTER, MS_MAGIC_EXIT,
  MS_MAGIC_COUNT
} MsMagicId;

typedef void (*MsClassChildVisitor)(struct MsObject* child, void* context);

MsResult msMagicNamesInit(MsState* L);
struct MsObject* msMagicFind(MsState* L, struct MsObject* obj, MsMagicId id);
MsResult msMagicCall(MsState* L, struct MsObject* obj, MsMagicId id, int argc,
    struct MsObject** argv, struct MsObject** out);
MsResult msObjectMagicBool(MsState* L, struct MsObject* obj, MsMagicId id,
    struct MsObject* argument, bool* out, bool* found);
MsResult msObjectTruthy(MsState* L, struct MsObject* obj, bool* out);
MsResult msObjectLength(MsState* L, struct MsObject* obj, int64_t* out);
MsResult msObjectEq(MsState* L, struct MsObject* a, struct MsObject* b, bool* out);
MsResult msObjectNe(MsState* L, struct MsObject* a, struct MsObject* b, bool* out);
MsResult msObjectHashValue(MsState* L, struct MsObject* obj, uint32_t* out);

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
bool msClassIsInstance(MsState* L, struct MsObject* obj, struct MsObject* classObj);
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
