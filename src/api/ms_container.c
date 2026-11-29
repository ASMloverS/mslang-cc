#include <mslang/container.h>

#include "object/ms_class.h"
#include "object/ms_dict.h"
#include "object/ms_list.h"
#include "object/ms_operator.h"
#include "object/ms_string.h"
#include "vm/ms_state_internal.h"

int64_t msLen(MsState* L, MsObject* container) {
  if (L == NULL) {
    return -1;
  }
  if (container == NULL) {
    msRaiseTypeError(L, "msLen() requires a container");
    return -1;
  }
  int64_t magicLength = -1;
  if (msObjectLength(L, container, &magicLength) != MS_OK) {
    return -1;
  }
  if (magicLength >= 0) {
    return magicLength;
  }
  switch (msObjectTag(container)) {
    case MS_TYPE_STRING:
      return msStringByteLen((struct MsString*)container);
    case MS_TYPE_LIST:
      return msListLen((struct MsList*)container);
    case MS_TYPE_DICT:
      return msDictLen((struct MsDict*)container);
    default:
      msRaiseTypeError(L, "msLen() requires a string, list, or dict");
      return -1;
  }
}

MsObject* msListGet(MsState* L, MsObject* list, int64_t index) {
  if (L == NULL) {
    return NULL;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListGet() requires a list");
    return NULL;
  }
  return msListGetValue(L, (struct MsList*)list, index);
}

void msListSet(MsState* L, MsObject* list, int64_t index, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListSet() requires a list");
    return;
  }
  if (value == NULL) {
    msRaiseTypeError(L, "msListSet() value must not be null");
    return;
  }
  (void)msListSetValue(L, (struct MsList*)list, index, value);
}

void msListAppend(MsState* L, MsObject* list, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (list == NULL || msObjectTag(list) != MS_TYPE_LIST) {
    msRaiseTypeError(L, "msListAppend() requires a list");
    return;
  }
  if (value == NULL) {
    msRaiseTypeError(L, "msListAppend() value must not be null");
    return;
  }
  (void)msListAppendValue(L, (struct MsList*)list, value);
}

MsObject* msDictGet(MsState* L, MsObject* dict, MsObject* key) {
  if (L == NULL) {
    return NULL;
  }
  if (dict == NULL || msObjectTag(dict) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "msDictGet() requires a dict");
    return NULL;
  }
  if (key == NULL) {
    msRaiseTypeError(L, "msDictGet() key must not be null");
    return NULL;
  }
  struct MsObject* value = msDictGetValue(L, (struct MsDict*)dict, key);
  if (value != NULL) {
    return value;
  }
  return msStateErrorResult(L) == MS_OK ? msNewNil(L) : NULL;
}

void msDictSet(MsState* L, MsObject* dict, MsObject* key, MsObject* value) {
  if (L == NULL) {
    return;
  }
  if (dict == NULL || msObjectTag(dict) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "msDictSet() requires a dict");
    return;
  }
  if (key == NULL) {
    msRaiseTypeError(L, "msDictSet() key must not be null");
    return;
  }
  if (value == NULL) {
    msRaiseTypeError(L, "msDictSet() value must not be null");
    return;
  }
  (void)msDictSetValue(L, (struct MsDict*)dict, key, value);
}

bool msDictContains(MsState* L, MsObject* dict, MsObject* key) {
  if (L == NULL) {
    return false;
  }
  if (dict == NULL || msObjectTag(dict) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "msDictContains() requires a dict");
    return false;
  }
  if (key == NULL) {
    msRaiseTypeError(L, "msDictContains() key must not be null");
    return false;
  }
  return msDictContainsKey(L, (struct MsDict*)dict, key);
}

void msDictDelete(MsState* L, MsObject* dict, MsObject* key) {
  if (L == NULL) {
    return;
  }
  if (dict == NULL || msObjectTag(dict) != MS_TYPE_DICT) {
    msRaiseTypeError(L, "msDictDelete() requires a dict");
    return;
  }
  if (key == NULL) {
    msRaiseTypeError(L, "msDictDelete() key must not be null");
    return;
  }
  (void)msDictDeleteKey(L, (struct MsDict*)dict, key);
}

MsObject* msStrConcat(MsState* L, MsObject* a, MsObject* b) {
  if (L == NULL) {
    return NULL;
  }
  if (a == NULL || b == NULL || msObjectTag(a) != MS_TYPE_STRING || msObjectTag(b) != MS_TYPE_STRING) {
    msRaiseTypeError(L, "msStrConcat() requires two strings");
    return NULL;
  }
  size_t rootCount = L->gc.rootCount;
  if (msGcRootPush(L, a) != MS_OK || msGcRootPush(L, b) != MS_OK) {
    L->gc.rootCount = rootCount;
    return NULL;
  }
  struct MsObject* result = msObjectBinaryOp(L, MS_OP_ADD, a, b);
  while (L->gc.rootCount > rootCount) {
    msGcRootPop(L);
  }
  return result;
}
