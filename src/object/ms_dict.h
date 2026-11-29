#ifndef MSLANG_SRC_OBJECT_MS_DICT_H_
#define MSLANG_SRC_OBJECT_MS_DICT_H_

#include <stdbool.h>
#include <stdint.h>

#include <mslang/state.h>

#include "object/ms_object.h"

struct MsDictEntry {
  struct MsObject* key;
  struct MsObject* value;
  uint32_t hash;
};

struct MsDict {
  struct MsObjectHeader header;
  struct MsDictEntry* entries;
  int64_t entriesLen;
  int64_t used;
  int64_t fill;
  int32_t* indices;
  int64_t mask;
  uint64_t mutationVersion;
};

struct MsObject* msNewDict(MsState* L);
MsResult msDictSetValue(MsState* L, struct MsDict* dict, struct MsObject* key, struct MsObject* value);
MsResult msDictSetValueHashed(MsState* L, struct MsDict* dict, struct MsObject* key, struct MsObject* value,
    uint32_t hash);
struct MsObject* msDictGetValue(MsState* L, struct MsDict* dict, struct MsObject* key);
bool msDictContainsKey(MsState* L, struct MsDict* dict, struct MsObject* key);
MsResult msDictDeleteKey(MsState* L, struct MsDict* dict, struct MsObject* key);
MsResult msDictRemoveEntryHashed(MsState* L, struct MsDict* dict, struct MsObject* key,
    uint32_t hash, bool raiseMissing, struct MsObject** valueOut);
struct MsObject* msDictPop(MsState* L, struct MsDict* dict, struct MsObject* key);
bool msDictEqual(MsState* L, struct MsDict* a, struct MsDict* b);
MsResult msDictUpdate(MsState* L, struct MsDict* dst, struct MsDict* src);
bool msDictNext(const struct MsDict* dict, int64_t* cursor, struct MsObject** key, struct MsObject** value);
struct MsObject* msDictMethod(MsState* L, struct MsString* name, bool create);
void msDictReleaseStorage(struct MsDict* dict);

static inline int64_t msDictLen(const struct MsDict* dict) {
  return dict->used;
}

#endif  // MSLANG_SRC_OBJECT_MS_DICT_H_
