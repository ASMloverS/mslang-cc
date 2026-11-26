#include "object/ms_string.h"

#include <string.h>

#include "core/ms_common.h"
#include "core/ms_memory.h"
#include "object/ms_list.h"
#include "object/ms_str_op.h"
#include "vm/ms_function.h"
#include "vm/ms_state_internal.h"

// FNV-1a, 32-bit: offset basis 2166136261, prime 16777619.
static uint32_t msStringFnv1a(const char* data, size_t len) {
  uint32_t hash = 2166136261u;
  for (size_t i = 0; i < len; ++i) {
    hash ^= (uint8_t)data[i];
    hash *= 16777619u;
  }
  return hash;
}

// Open-addressing intern table: linear probing over the cached hash, load
// factor 0.75 with doubling rehash. Buckets hold MsString*; NULL means empty.
static struct MsString* msStringInternFind(const struct MsHeap* heap, const char* data,
                                           size_t len, uint32_t hash) {
  MS_ASSERT(heap->internSlots != NULL);
  MS_ASSERT(heap->internCap > 0);
  size_t mask = heap->internCap - 1;
  size_t idx = hash & mask;
  while (heap->internSlots[idx] != NULL) {
    struct MsString* s = heap->internSlots[idx];
    if (s->hash == hash && s->byteLen == len
        && (len == 0 || memcmp(s->data, data, len) == 0)) {
      return s;
    }
    idx = (idx + 1) & mask;
  }
  return NULL;
}

// Inserts an already-allocated string; caller guarantees a free slot exists.
static void msStringInternInsert(struct MsHeap* heap, struct MsString* s) {
  size_t mask = heap->internCap - 1;
  size_t idx = s->hash & mask;
  while (heap->internSlots[idx] != NULL) {
    idx = (idx + 1) & mask;
  }
  heap->internSlots[idx] = s;
  ++heap->internLen;
}

static bool msStringInternGrow(struct MsHeap* heap) {
  size_t newCap = heap->internCap * 2;
  struct MsString** newSlots = (struct MsString**)msAlloc(newCap * sizeof(*newSlots));
  if (newSlots == NULL) {
    return false;
  }
  memset(newSlots, 0, newCap * sizeof(*newSlots));
  for (size_t i = 0; i < heap->internCap; ++i) {
    struct MsString* s = heap->internSlots[i];
    if (s == NULL) {
      continue;
    }
    size_t idx = s->hash & (newCap - 1);
    while (newSlots[idx] != NULL) {
      idx = (idx + 1) & (newCap - 1);
    }
    newSlots[idx] = s;
  }
  msFree(heap->internSlots);
  heap->internSlots = newSlots;
  heap->internCap = newCap;
  return true;
}

static struct MsString* msStringAlloc(struct MsHeap* heap, const char* data, size_t len,
                                      uint32_t hash) {
  struct MsString* s = (struct MsString*)msObjectAlloc(heap, MS_TYPE_STRING,
                                                       sizeof(struct MsString) + len + 1);
  if (s == NULL) {
    return NULL;
  }
  s->hash = hash;
  s->byteLen = len;
  if (len > 0) {
    memcpy(s->data, data, len);
  }
  s->data[len] = '\0';
  return s;
}

struct MsString* msStringNew(struct MsHeap* heap, const char* data, size_t len) {
  MS_ASSERT(heap != NULL);
  MS_ASSERT(data != NULL || len == 0);
  if (len > SIZE_MAX - sizeof(struct MsString) - 1) {
    return NULL;
  }
  uint32_t hash = msStringFnv1a(data, len);
  if (len > MS_STRING_SHORT_MAX_LEN) {
    return msStringAlloc(heap, data, len, hash);
  }
  // Lookup hashes the input bytes in place: no allocate-then-discard on a hit.
  struct MsString* found = msStringInternFind(heap, data, len, hash);
  if (found != NULL) {
    return found;
  }
  if ((heap->internLen + 1) * 4 > heap->internCap * 3 && !msStringInternGrow(heap)) {
    return NULL;
  }
  struct MsString* s = msStringAlloc(heap, data, len, hash);
  if (s == NULL) {
    return NULL;
  }
  // The intern table is a GC root, so interned strings remain until state
  // destruction even when no other object references them.
  msStringInternInsert(heap, s);
  return s;
}

struct MsString* msStringFromCStr(struct MsHeap* heap, const char* cstr) {
  MS_ASSERT(heap != NULL);
  MS_ASSERT(cstr != NULL);
  return msStringNew(heap, cstr, strlen(cstr));
}

bool msStringEquals(const struct MsString* a, const struct MsString* b) {
  MS_ASSERT(a != NULL);
  MS_ASSERT(b != NULL);
  if (a == b) {
    return true;
  }
  if (a->byteLen != b->byteLen) {
    return false;
  }
  return a->byteLen == 0 || memcmp(a->data, b->data, a->byteLen) == 0;
}

void msStringInternRemove(struct MsHeap* heap, const struct MsString* s) {
  MS_ASSERT(heap != NULL);
  MS_ASSERT(s != NULL);
  if (heap->internSlots == NULL) {
    return;
  }
  size_t mask = heap->internCap - 1;
  size_t idx = s->hash & mask;
  while (heap->internSlots[idx] != NULL && heap->internSlots[idx] != s) {
    idx = (idx + 1) & mask;
  }
  if (heap->internSlots[idx] == NULL) {
    return;                       // not interned (e.g. long string)
  }
  // Backward-shift deletion: an entry may move into the hole only when the
  // hole lies on its own probe path, so no lookup chain is broken.
  size_t hole = idx;
  for (size_t i = (idx + 1) & mask; heap->internSlots[i] != NULL; i = (i + 1) & mask) {
    size_t home = heap->internSlots[i]->hash & mask;
    if (((hole - home) & mask) < ((i - home) & mask)) {
      heap->internSlots[hole] = heap->internSlots[i];
      hole = i;
    }
  }
  heap->internSlots[hole] = NULL;
  --heap->internLen;
}

static const struct MsString* msStringMethodReceiver(MsState* L, const char* name, int64_t argc,
    struct MsObject** argv, int64_t expected) {
  if (argc != expected) {
    msRaiseTypeError(L, "str.%s() expects %lld argument(s)", name, (long long)(expected - 1));
    return NULL;
  }
  if (argv == NULL || argv[0] == NULL || msObjectTag(argv[0]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "str.%s() requires a str receiver", name);
    return NULL;
  }
  return (const struct MsString*)argv[0];
}

static bool msStringMethodStatus(MsState* L, MsResult status) {
  if (status == MS_OK) {
    return true;
  }
  if (status == MS_ERROR_OOM) {
    msStateSetOom(L);
  } else {
    msRaiseRuntimeError(L, "invalid UTF-8 string operation");
  }
  return false;
}

static struct MsObject* msStringMethodBoxBuffer(MsState* L, struct MsStrBuf* buffer) {
  struct MsObject* result = msNewStringN(L, buffer->data, buffer->len);
  msStrBufFree(buffer);
  return result;
}

static struct MsObject* msStringLenMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "len", argc, argv, 1);
  if (text == NULL) {
    return NULL;
  }
  size_t count = msUtf8RuneCount(msStringData(text), msStringByteLen(text));
  if (count > INT64_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  return msNewInt(L, (int64_t)count);
}

static struct MsObject* msStringCaseMethod(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool uppercase) {
  const struct MsString* text = msStringMethodReceiver(L, name, argc, argv, 1);
  if (text == NULL) {
    return NULL;
  }
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = uppercase
      ? msStrOpToUpper(msStringData(text), msStringByteLen(text), &buffer)
      : msStrOpToLower(msStringData(text), msStringByteLen(text), &buffer);
  if (!msStringMethodStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return msStringMethodBoxBuffer(L, &buffer);
}

static struct MsObject* msStringToUpperMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  return msStringCaseMethod(L, argc, argv, "toUpper", true);
}

static struct MsObject* msStringToLowerMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  return msStringCaseMethod(L, argc, argv, "toLower", false);
}

static struct MsObject* msStringMethodListFromSlices(MsState* L, const struct MsStrSlice* slices,
    size_t count) {
  if (count > INT64_MAX) {
    msStateSetOom(L);
    return NULL;
  }
  size_t rootDepth = L->gc.rootCount;
  struct MsObject* result = msNewList(L, (int64_t)count);
  if (result == NULL) {
    return NULL;
  }
  if (msGcRootPush(L, result) != MS_OK) {
    result = NULL;
  }
  for (size_t i = 0; result != NULL && i < count; ++i) {
    struct MsObject* item = msNewStringN(L, slices[i].data, slices[i].len);
    if (item == NULL || msGcRootPush(L, item) != MS_OK) {
      result = NULL;
      break;
    }
    if (msListAppendValue(L, (struct MsList*)result, item) != MS_OK) {
      result = NULL;
    }
    msGcRootPop(L);
  }
  while (L->gc.rootCount > rootDepth) {
    msGcRootPop(L);
  }
  return result;
}

static struct MsObject* msStringSplitMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "split", argc, argv, 2);
  if (text == NULL) {
    return NULL;
  }
  if (argv[1] == NULL || msObjectTag(argv[1]) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "str.split() separator must be str");
    return NULL;
  }
  const struct MsString* separator = (const struct MsString*)argv[1];
  struct MsStrSlice* slices = NULL;
  size_t count = 0;
  MsResult status = msStrOpSplit(msStringData(text), msStringByteLen(text),
      msStringData(separator), msStringByteLen(separator), -1, &slices, &count);
  if (!msStringMethodStatus(L, status)) {
    msFree(slices);
    return NULL;
  }
  struct MsObject* result = msStringMethodListFromSlices(L, slices, count);
  msFree(slices);
  return result;
}

static struct MsObject* msStringJoinMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* separator = msStringMethodReceiver(L, "join", argc, argv, 2);
  if (separator == NULL) {
    return NULL;
  }
  if (argv[1] == NULL || msObjectTag(argv[1]) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "str.join() requires a list[str]");
    return NULL;
  }
  const struct MsList* list = (const struct MsList*)argv[1];
  for (int64_t i = 0; i < list->len; ++i) {
    if (list->items[i] == NULL || msObjectTag(list->items[i]) != MS_TYPE_STRING) {
      msRaiseTypeError(L, "str.join() list elements must all be str");
      return NULL;
    }
  }
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = MS_OK;
  for (int64_t i = 0; i < list->len && status == MS_OK; ++i) {
    if (i > 0) {
      status = msStrBufPut(&buffer, msStringData(separator), msStringByteLen(separator));
    }
    const struct MsString* item = (const struct MsString*)list->items[i];
    if (status == MS_OK) {
      status = msStrBufPut(&buffer, msStringData(item), msStringByteLen(item));
    }
  }
  if (!msStringMethodStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return msStringMethodBoxBuffer(L, &buffer);
}

static bool msStringMethodPart(MsState* L, struct MsObject* value, const char* name,
    const struct MsString** part) {
  if (value == NULL || msObjectTag(value) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "str.%s() argument must be str", name);
    return false;
  }
  *part = (const struct MsString*)value;
  return true;
}

static struct MsObject* msStringContainsMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "contains", argc, argv, 2);
  const struct MsString* part = NULL;
  if (text == NULL || !msStringMethodPart(L, argv[1], "contains", &part)) {
    return NULL;
  }
  bool found = msStrOpIndex(msStringData(text), msStringByteLen(text),
      msStringData(part), msStringByteLen(part)) >= 0;
  return msNewBool(L, found);
}

static struct MsObject* msStringAffixMethod(MsState* L, int64_t argc, struct MsObject** argv,
    const char* name, bool prefix) {
  const struct MsString* text = msStringMethodReceiver(L, name, argc, argv, 2);
  const struct MsString* part = NULL;
  if (text == NULL || !msStringMethodPart(L, argv[1], name, &part)) {
    return NULL;
  }
  size_t textLen = msStringByteLen(text);
  size_t partLen = msStringByteLen(part);
  bool found = partLen <= textLen;
  if (found) {
    size_t offset = prefix ? 0 : textLen - partLen;
    found = memcmp(msStringData(text) + offset, msStringData(part), partLen) == 0;
  }
  return msNewBool(L, found);
}

static struct MsObject* msStringHasPrefixMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  return msStringAffixMethod(L, argc, argv, "hasPrefix", true);
}

static struct MsObject* msStringHasSuffixMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  return msStringAffixMethod(L, argc, argv, "hasSuffix", false);
}

static struct MsObject* msStringReplaceMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "replace", argc, argv, 3);
  const struct MsString* oldString = NULL;
  const struct MsString* newString = NULL;
  if (text == NULL || !msStringMethodPart(L, argv[1], "replace", &oldString)
      || !msStringMethodPart(L, argv[2], "replace", &newString)) {
    return NULL;
  }
  struct MsStrBuf buffer;
  msStrBufInit(&buffer);
  MsResult status = msStrOpReplace(msStringData(text), msStringByteLen(text),
      msStringData(oldString), msStringByteLen(oldString), msStringData(newString),
      msStringByteLen(newString), -1, &buffer);
  if (!msStringMethodStatus(L, status)) {
    msStrBufFree(&buffer);
    return NULL;
  }
  return msStringMethodBoxBuffer(L, &buffer);
}

static struct MsObject* msStringTrimSpaceMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "trimSpace", argc, argv, 1);
  if (text == NULL) {
    return NULL;
  }
  struct MsStrSlice trimmed = msStrOpTrimSpace(msStringData(text), msStringByteLen(text));
  return msNewStringN(L, trimmed.data, trimmed.len);
}

static struct MsObject* msStringIndexOfMethod(MsState* L, int64_t argc, struct MsObject** argv) {
  const struct MsString* text = msStringMethodReceiver(L, "indexOf", argc, argv, 2);
  const struct MsString* part = NULL;
  if (text == NULL || !msStringMethodPart(L, argv[1], "indexOf", &part)) {
    return NULL;
  }
  const char* textData = msStringData(text);
  size_t textLen = msStringByteLen(text);
  int64_t byteOffset = msStrOpIndex(textData, textLen, msStringData(part), msStringByteLen(part));
  if (byteOffset < 0) {
    return msNewInt(L, -1);
  }
  return msNewInt(L, (int64_t)msUtf8ByteToRuneIndex(textData, textLen, (size_t)byteOffset));
}

struct MsStringMethodEntry {
  const char* name;
  MsCFunction func;
};

static const struct MsStringMethodEntry msStringMethodTable[] = {
  {"len", msStringLenMethod},
  {"toUpper", msStringToUpperMethod},
  {"toLower", msStringToLowerMethod},
  {"split", msStringSplitMethod},
  {"join", msStringJoinMethod},
  {"contains", msStringContainsMethod},
  {"hasPrefix", msStringHasPrefixMethod},
  {"hasSuffix", msStringHasSuffixMethod},
  {"replace", msStringReplaceMethod},
  {"trimSpace", msStringTrimSpaceMethod},
  {"indexOf", msStringIndexOfMethod},
};

struct MsObject* msStringMethod(MsState* L, struct MsString* name, bool create) {
  MS_ASSERT(L != NULL && name != NULL);
  for (size_t i = 0; i < MS_ARRAY_LEN(msStringMethodTable); ++i) {
    const struct MsStringMethodEntry* entry = &msStringMethodTable[i];
    if (msStringByteLen(name) != strlen(entry->name)
        || memcmp(msStringData(name), entry->name, msStringByteLen(name)) != 0) {
      continue;
    }
    if (!create) {
      return (struct MsObject*)name;
    }
    if (L->stringMethods[i] != NULL) {
      return L->stringMethods[i];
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
    L->stringMethods[i] = method;
    return method;
  }
  return NULL;
}
