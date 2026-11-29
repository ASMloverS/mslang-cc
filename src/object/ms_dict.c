#include "object/ms_dict.h"

#include <string.h>

#include "core/ms_memory.h"
#include "object/ms_list.h"
#include "object/ms_string.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

#define MS_DICT_MAX_MUTATION_RETRIES 32

static int64_t msDictNextSlot(int64_t slot, int64_t mask) {
  return (slot + 1) & mask;
}

static bool msDictKeysEqual(MsState* L, const struct MsObject* a, const struct MsObject* b, bool* failed) {
  MsResult previousResult = msStateErrorResult(L);
  const struct MsObject* previousError = L->error;
  bool equal = false;
  (void)msObjectEq(L, (struct MsObject*)a, (struct MsObject*)b, &equal);
  MsResult result = msStateErrorResult(L);
  // Read-only lookup remains usable with a sticky error; only a new comparison
  // error aborts probing.
  *failed = result != MS_OK
      && (previousResult == MS_OK || previousResult != result || previousError != L->error);
  return equal;
}

static int64_t msDictFindEntry(MsState* L, const struct MsDict* dict, const struct MsObject* key,
    uint32_t hash, int64_t* slotOut) {
  int retries = 0;
  for (;;) {
    if (dict->indices == NULL) {
      return -1;
    }
    uint64_t version = dict->mutationVersion;
    int64_t slot = (int64_t)(hash & (uint32_t)dict->mask);
    int64_t size = dict->mask + 1;
    bool changed = false;
    for (int64_t probes = 0; probes < size && dict->indices[slot] != 0; ++probes) {
      int32_t stored = dict->indices[slot];
      if (stored > 0) {
        int64_t entryIndex = (int64_t)stored - 1;
        const struct MsDictEntry* entry = &dict->entries[entryIndex];
        if (entry->hash == hash) {
          bool failed = false;
          bool equal = msDictKeysEqual(L, entry->key, key, &failed);
          if (failed) {
            return -1;
          }
          if (version != dict->mutationVersion) {
            changed = true;
            break;
          }
          if (equal) {
            if (slotOut != NULL) {
              *slotOut = slot;
            }
            return entryIndex;
          }
        }
      }
      slot = msDictNextSlot(slot, dict->mask);
    }
    if (!changed) {
      return -1;
    }
    ++retries;
    if (retries > MS_DICT_MAX_MUTATION_RETRIES) {
      msRaiseRuntimeError(L, "dictionary changed repeatedly during comparison");
      return -1;
    }
  }
}

static MsResult msDictGrow(MsState* L, struct MsDict* dict) {
  int64_t oldSize = dict->mask + 1;
  if (oldSize > INT64_MAX / 2) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  int64_t newSize = oldSize == 0 ? 8 : oldSize * 2;
  if (newSize > INT32_MAX || (uint64_t)newSize > SIZE_MAX / sizeof(*dict->entries)
      || (uint64_t)newSize > SIZE_MAX / sizeof(*dict->indices)) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  struct MsDictEntry* entries = msAlloc((size_t)newSize * sizeof(*entries));
  if (entries == NULL) {
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  int32_t* indices = msAlloc((size_t)newSize * sizeof(*indices));
  if (indices == NULL) {
    msFree(entries);
    msStateSetOom(L);
    return MS_ERROR_OOM;
  }
  memset(entries, 0, (size_t)newSize * sizeof(*entries));
  memset(indices, 0, (size_t)newSize * sizeof(*indices));
  int64_t newMask = newSize - 1;
  int64_t newCount = 0;
  for (int64_t i = 0; i < dict->entriesLen; ++i) {
    struct MsDictEntry entry = dict->entries[i];
    if (entry.key == NULL) {
      continue;
    }
    int64_t slot = (int64_t)(entry.hash & (uint32_t)newMask);
    for (int64_t probes = 0; probes < newSize && indices[slot] != 0; ++probes) {
      slot = msDictNextSlot(slot, newMask);
    }
    if (indices[slot] != 0) {
      msFree(entries);
      msFree(indices);
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    entries[newCount] = entry;
    indices[slot] = (int32_t)(newCount + 1);
    ++newCount;
  }
  msFree(dict->entries);
  msFree(dict->indices);
  dict->entries = entries;
  dict->indices = indices;
  dict->entriesLen = newCount;
  dict->fill = newCount;
  dict->mask = newMask;
  ++dict->mutationVersion;
  msGcAccountAlloc(&L->gc, (size_t)newSize * (sizeof(*entries) + sizeof(*indices)));
  return MS_OK;
}

MsResult msDictSetValue(MsState* L, struct MsDict* dict, struct MsObject* key, struct MsObject* value) {
  MS_ASSERT(L != NULL && dict != NULL && key != NULL && value != NULL);
  uint32_t hash = 0;
  if (msObjectHashValue(L, key, &hash) != MS_OK) {
    return msStateErrorResult(L);
  }
  return msDictSetValueHashed(L, dict, key, value, hash);
}

MsResult msDictSetValueHashed(MsState* L, struct MsDict* dict, struct MsObject* key, struct MsObject* value,
    uint32_t hash) {
  MS_ASSERT(L != NULL && dict != NULL && key != NULL && value != NULL);
  int64_t existing = msDictFindEntry(L, dict, key, hash, NULL);
  if (msStateErrorResult(L) != MS_OK) {
    return msStateErrorResult(L);
  }
  if (existing >= 0) {
    dict->entries[existing].value = value;
    return MS_OK;
  }
  int64_t size = dict->mask + 1;
  if (size == 0 || dict->fill * 3 >= size * 2) {
    MsResult result = msDictGrow(L, dict);
    if (result != MS_OK) {
      return result;
    }
  }
  int64_t slot = -1;
  int retries = 0;
  for (;;) {
    if (dict->entriesLen >= INT32_MAX) {
      msStateSetOom(L);
      return MS_ERROR_OOM;
    }
    size = dict->mask + 1;
    slot = (int64_t)(hash & (uint32_t)dict->mask);
    for (int64_t probes = 0; probes < size && dict->indices[slot] != 0; ++probes) {
      int32_t stored = dict->indices[slot];
      if (stored > 0) {
        int64_t entryIndex = (int64_t)stored - 1;
        struct MsDictEntry* entry = &dict->entries[entryIndex];
        if (entry->hash == hash) {
          uint64_t version = dict->mutationVersion;
          bool failed = false;
          bool equal = msDictKeysEqual(L, entry->key, key, &failed);
          if (failed) {
            return msStateErrorResult(L);
          }
          if (version != dict->mutationVersion) {
            slot = -1;
            break;
          }
          if (equal) {
            dict->entries[entryIndex].value = value;
            return MS_OK;
          }
        }
      }
      slot = msDictNextSlot(slot, dict->mask);
    }
    if (slot < 0) {
      ++retries;
      if (retries > MS_DICT_MAX_MUTATION_RETRIES) {
        msRaiseRuntimeError(L, "dictionary changed repeatedly during comparison");
        return msStateErrorResult(L);
      }
      continue;
    }
    if (dict->indices[slot] == 0) {
      break;
    }
    MsResult result = msDictGrow(L, dict);
    if (result != MS_OK) {
      return result;
    }
  }
  int64_t entryIndex = dict->entriesLen++;
  ++dict->fill;
  dict->indices[slot] = (int32_t)(entryIndex + 1);
  dict->entries[entryIndex].key = key;
  dict->entries[entryIndex].value = value;
  dict->entries[entryIndex].hash = hash;
  ++dict->used;
  ++dict->mutationVersion;
  return MS_OK;
}

struct MsObject* msDictGetValue(MsState* L, struct MsDict* dict, struct MsObject* key) {
  MS_ASSERT(L != NULL && dict != NULL && key != NULL);
  uint32_t hash = 0;
  if (msObjectHashValue(L, key, &hash) != MS_OK) {
    return NULL;
  }
  int64_t entryIndex = msDictFindEntry(L, dict, key, hash, NULL);
  return entryIndex < 0 ? NULL : dict->entries[entryIndex].value;
}

bool msDictContainsKey(MsState* L, struct MsDict* dict, struct MsObject* key) {
  return msDictGetValue(L, dict, key) != NULL;
}

static MsResult msDictRemoveEntry(MsState* L, struct MsDict* dict, struct MsObject* key,
    bool raiseMissing, struct MsObject** valueOut) {
  MS_ASSERT(L != NULL && dict != NULL && key != NULL);
  uint32_t hash = 0;
  if (msObjectHashValue(L, key, &hash) != MS_OK) {
    return msStateErrorResult(L);
  }
  return msDictRemoveEntryHashed(L, dict, key, hash, raiseMissing, valueOut);
}

MsResult msDictRemoveEntryHashed(MsState* L, struct MsDict* dict, struct MsObject* key,
    uint32_t hash, bool raiseMissing, struct MsObject** valueOut) {
  MS_ASSERT(L != NULL && dict != NULL && key != NULL);
  if (valueOut != NULL) {
    *valueOut = NULL;
  }
  int64_t slot = -1;
  int64_t entryIndex = msDictFindEntry(L, dict, key, hash, &slot);
  if (msStateErrorResult(L) != MS_OK) {
    return msStateErrorResult(L);
  }
  if (entryIndex < 0) {
    if (raiseMissing) {
      msRaiseRuntimeError(L, "KeyError");
      return msStateErrorResult(L);
    }
    return MS_OK;
  }
  if (valueOut != NULL) {
    *valueOut = dict->entries[entryIndex].value;
  }
  dict->indices[slot] = -(int32_t)(entryIndex + 1);
  dict->entries[entryIndex].key = NULL;
  dict->entries[entryIndex].value = NULL;
  dict->entries[entryIndex].hash = 0;
  --dict->used;
  ++dict->mutationVersion;
  return MS_OK;
}

MsResult msDictDeleteKey(MsState* L, struct MsDict* dict, struct MsObject* key) {
  return msDictRemoveEntry(L, dict, key, true, NULL);
}

struct MsObject* msDictPop(MsState* L, struct MsDict* dict, struct MsObject* key) {
  struct MsObject* value = NULL;
  return msDictRemoveEntry(L, dict, key, true, &value) == MS_OK ? value : NULL;
}

bool msDictEqual(MsState* L, struct MsDict* a, struct MsDict* b) {
  MS_ASSERT(L != NULL && a != NULL && b != NULL);
  if (a == b) {
    return true;
  }
  if (a->used != b->used) {
    return false;
  }
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  while (msDictNext(a, &cursor, &key, &value)) {
    uint32_t hash = 0;
    if (msObjectHashValue(L, key, &hash) != MS_OK) {
      return false;
    }
    int64_t entryIndex = msDictFindEntry(L, b, key, hash, NULL);
    if (msStateErrorResult(L) != MS_OK) {
      return false;
    }
    if (entryIndex < 0) {
      return false;
    }
    bool equal = false;
    if (msObjectEq(L, value, b->entries[entryIndex].value, &equal) != MS_OK || !equal) {
      return false;
    }
  }
  return true;
}

MsResult msDictUpdate(MsState* L, struct MsDict* dst, struct MsDict* src) {
  MS_ASSERT(L != NULL && dst != NULL && src != NULL);
  if (dst == src) {
    return MS_OK;
  }
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  while (msDictNext(src, &cursor, &key, &value)) {
    MsResult result = msDictSetValue(L, dst, key, value);
    if (result != MS_OK) {
      return result;
    }
  }
  return MS_OK;
}

bool msDictNext(const struct MsDict* dict, int64_t* cursor, struct MsObject** key, struct MsObject** value) {
  MS_ASSERT(dict != NULL);
  MS_ASSERT(cursor != NULL);
  MS_ASSERT(key != NULL);
  MS_ASSERT(value != NULL);
  while (*cursor >= 0 && *cursor < dict->entriesLen) {
    const struct MsDictEntry* entry = &dict->entries[*cursor];
    ++*cursor;
    if (entry->key == NULL) {
      continue;
    }
    *key = entry->key;
    *value = entry->value;
    return true;
  }
  return false;
}

static struct MsDict* msDictMethodSelf(MsState* L, const char* name, int64_t argc,
    struct MsObject** argv, int64_t minArgs, int64_t maxArgs) {
  if (argc < minArgs || argc > maxArgs) {
    if (minArgs != maxArgs) {
      msRaiseTypeError(L, "%s() takes %lld or %lld arguments", name, (long long)minArgs - 1,
          (long long)maxArgs - 1);
      return NULL;
    }
    int64_t visible = minArgs - 1;
    if (visible == 0) {
      msRaiseTypeError(L, "%s() takes no arguments", name);
    } else {
      msRaiseTypeError(L, "%s() takes exactly %lld argument%s", name, (long long)visible,
          visible == 1 ? "" : "s");
    }
    return NULL;
  }
  if (argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "%s() requires a dict receiver", name);
    return NULL;
  }
  return (struct MsDict*)argv[0];
}

static struct MsObject* msDictGetMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.get", argc, argv, 2, 3);
  if (dict == NULL) {
    return NULL;
  }
  struct MsObject* value = msDictGetValue(L, dict, argv[1]);
  if (value != NULL) {
    return value;
  }
  if (msStateErrorResult(L) != MS_OK) {
    return NULL;
  }
  return argc == 3 ? argv[2] : msNewNil(L);
}

static struct MsObject* msDictPopMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.pop", argc, argv, 2, 3);
  if (dict == NULL) {
    return NULL;
  }
  struct MsObject* value = NULL;
  if (msDictRemoveEntry(L, dict, argv[1], argc == 2, &value) != MS_OK) {
    return NULL;
  }
  return value == NULL ? argv[2] : value;
}

enum MsDictSnapshotKind {
  MS_DICT_SNAPSHOT_KEYS,
  MS_DICT_SNAPSHOT_VALUES,
  MS_DICT_SNAPSHOT_ITEMS,
};

static struct MsObject* msDictSnapshot(MsState* L, struct MsDict* dict, enum MsDictSnapshotKind kind) {
  struct MsObject* resultObject = msNewList(L, dict->used);
  if (resultObject == NULL) {
    return NULL;
  }
  if (msVmRootPush(L, resultObject) != MS_OK) {
    return NULL;
  }
  struct MsList* result = (struct MsList*)resultObject;
  int64_t cursor = 0;
  struct MsObject* key = NULL;
  struct MsObject* value = NULL;
  while (msDictNext(dict, &cursor, &key, &value)) {
    if (kind != MS_DICT_SNAPSHOT_ITEMS) {
      struct MsObject* element = kind == MS_DICT_SNAPSHOT_KEYS ? key : value;
      if (msListAppendValue(L, result, element) != MS_OK) {
        msVmRootPop(L);
        return NULL;
      }
      continue;
    }
    struct MsObject* itemObject = msNewList(L, 2);
    if (itemObject == NULL) {
      msVmRootPop(L);
      return NULL;
    }
    if (msVmRootPush(L, itemObject) != MS_OK) {
      msVmRootPop(L);
      return NULL;
    }
    struct MsList* item = (struct MsList*)itemObject;
    if (msListAppendValue(L, item, key) != MS_OK
        || msListAppendValue(L, item, value) != MS_OK
        || msListAppendValue(L, result, itemObject) != MS_OK) {
      msVmRootPop(L);
      msVmRootPop(L);
      return NULL;
    }
    msVmRootPop(L);
  }
  msVmRootPop(L);
  return resultObject;
}

static struct MsObject* msDictKeysMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.keys", argc, argv, 1, 1);
  return dict == NULL ? NULL : msDictSnapshot(L, dict, MS_DICT_SNAPSHOT_KEYS);
}

static struct MsObject* msDictValuesMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.values", argc, argv, 1, 1);
  return dict == NULL ? NULL : msDictSnapshot(L, dict, MS_DICT_SNAPSHOT_VALUES);
}

static struct MsObject* msDictItemsMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.items", argc, argv, 1, 1);
  return dict == NULL ? NULL : msDictSnapshot(L, dict, MS_DICT_SNAPSHOT_ITEMS);
}

static struct MsObject* msDictUpdateMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  struct MsDict* dict = msDictMethodSelf(L, "dict.update", argc, argv, 2, 2);
  if (dict == NULL) {
    return NULL;
  }
  if (msObjectTag(argv[1]) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "dict.update() argument must be dict");
    return NULL;
  }
  if (msDictUpdate(L, dict, (struct MsDict*)argv[1]) != MS_OK) {
    return NULL;
  }
  return msNewNil(L);
}

struct MsDictMethodEntry {
  const char* name;
  MsCFunction func;
};

static const struct MsDictMethodEntry msDictMethodTable[] = {
  {"get", msDictGetMethod},
  {"pop", msDictPopMethod},
  {"keys", msDictKeysMethod},
  {"values", msDictValuesMethod},
  {"items", msDictItemsMethod},
  {"update", msDictUpdateMethod},
};

struct MsObject* msDictMethod(MsState* L, struct MsString* name, bool create) {
  MS_ASSERT(L != NULL && name != NULL);
  for (size_t i = 0; i < MS_ARRAY_LEN(msDictMethodTable); ++i) {
    const struct MsDictMethodEntry* entry = &msDictMethodTable[i];
    if (msStringByteLen(name) != strlen(entry->name)
        || memcmp(msStringData(name), entry->name, msStringByteLen(name)) != 0) {
      continue;
    }
    if (!create) {
      return (struct MsObject*)name;
    }
    if (L->dictMethods[i] != NULL) {
      return L->dictMethods[i];
    }
    struct MsString* methodName = msStringFromCStr(&L->heap, entry->name);
    if (methodName == NULL) {
      msStateSetOom(L);
      return NULL;
    }
    struct MsObject* method = msNewCFunction(L, methodName, entry->func);
    if (method == NULL) {
      return NULL;
    }
    L->dictMethods[i] = method;
    return method;
  }
  return NULL;
}

void msDictReleaseStorage(struct MsDict* dict) {
  MS_ASSERT(dict != NULL);
  msFree(dict->entries);
  msFree(dict->indices);
  dict->entries = NULL;
  dict->entriesLen = 0;
  dict->used = 0;
  dict->fill = 0;
  dict->indices = NULL;
  dict->mask = -1;
}
