#include <errno.h>
#include <math.h>
#include <stdalign.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <mslang/mslang.h>

#include "ms_test.h"

MS_TEST(cApi, publicSurfaceAndLifecycle) {
  MS_ASSERT_EQ(0, MS_TYPE_NIL);
  MS_ASSERT_EQ(4, MS_TYPE_STR);
  MS_ASSERT_EQ(0, MS_VERSION_MAJOR);
  MS_ASSERT_EQ(1, MS_VERSION_MINOR);
  MS_ASSERT_EQ(0, MS_VERSION_PATCH);
  MS_ASSERT_TRUE(strcmp(msVersionString(), "0.1.0") == 0);

  msCloseState(NULL);
  MsState* L = msNewStateWithConfig(NULL);
  MS_ASSERT_TRUE(L != NULL);
  msCloseState(L);
}

MS_TEST(cApi, evalAndGlobals) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalStringAs(
    L, "answer := 40\nassert(answer == 40)\nfunc addTwo(v) {\n    return v + 2\n}\n", "globals.ms"));
  MS_ASSERT_TRUE(msGetGlobal(L, "answer") != NULL);
  MS_ASSERT_TRUE(msGetGlobal(L, "missing") == msNewNil(L));
  MsObject* value = msNewInt(L, 7);
  msRootPush(L, value);
  msSetGlobal(L, "answer", value);
  msRootPop(L);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(addTwo(answer) == 9)"));
  MsConfig config = {.gcThresholdBytes = 4096};
  MsState* configured = msNewStateWithConfig(&config);
  MS_ASSERT_TRUE(configured != NULL);
  msCloseState(configured);
  msCloseState(L);
}

MS_TEST(cApi, bigIntFromString) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MsObject* big = msNewIntFromString(L, "1267650600228229401496703205376", 10);
  MS_ASSERT_TRUE(big != NULL);
  msRootPush(L, big);
  MS_ASSERT_EQ(MS_TYPE_INT, msTypeOf(big));
  MS_ASSERT_TRUE(msAsFloat(L, big) == 1267650600228229401496703205376.0);
  MS_ASSERT_EQ(0, msAsInt(L, big));
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  msSetGlobal(L, "big", big);
  msRootPop(L);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(str(big) == \"1267650600228229401496703205376\")"));

  MsObject* negative = msNewIntFromString(L, "-8000000000000000", 16);
  MS_ASSERT_TRUE(negative != NULL);
  msRootPush(L, negative);
  MS_ASSERT_EQ(INT64_MIN, msAsInt(L, negative));
  msRootPop(L);
  MsObject* base36 = msNewIntFromString(L, "zz", 36);
  MS_ASSERT_TRUE(base36 != NULL);
  MS_ASSERT_EQ(1295, msAsInt(L, base36));
  MS_ASSERT_TRUE(msNewIntFromString(L, "12x", 10) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msNewIntFromString(L, "10", 1) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msNewIntFromString(L, "", 10) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  msCloseState(L);
}

MS_TEST(cApi, syntaxAndRuntimeResults) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_ERROR_SYNTAX, msEvalStringAs(L, "func broken(\n", "broken.ms"));
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL && strstr(message, "broken.ms") != NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(L, "assert(false)\n"));
  MS_ASSERT_EQ(MS_OK, msEvalString(L, "assert(true)\n"));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "raise ValueError(\"x\")\n", "raise.ms"));
  error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  MS_ASSERT_EQ(MS_TYPE_INSTANCE, msTypeOf(error));
  message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL);
  if (message != NULL) {
    MS_ASSERT_EQ(0, strcmp(message, "ValueError: x"));
  }
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "1 / 0\n", "divide.ms"));
  error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  MS_ASSERT_EQ(MS_TYPE_INSTANCE, msTypeOf(error));
  message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL);
  if (message != NULL) {
    MS_ASSERT_EQ(0, strcmp(message, "ZeroDivisionError: division by zero"));
  }
  msCloseState(L);
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(push)
#pragma warning(disable: 4996)
#endif

MS_TEST(cApi, errorHelpersAndArbitraryObjects) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_TRUE(!msErrorOccurred(L));

  msRaiseTypeError(L, "bad %s", "value");
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  MS_ASSERT_TRUE(strstr(msAsCString(L, error), "TypeError: bad value") != NULL);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  msRootPush(L, error);
  msRaise(L, error);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MS_ASSERT_TRUE(msErrorGet(L) == error);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  msRootPop(L);

  msRaiseValueError(L, "bad %s", "value");
  error = msErrorGet(L);
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL && strcmp(message, "ValueError: bad value") == 0);
  msRaiseValueError(L, "clear me");
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  msRaiseRuntimeError(L, "runtime %s", "failure");
  error = msErrorGet(L);
  message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL && strcmp(message, "runtime failure") == 0);

  msRaiseOSError(L, ENOENT, "open %s", "file");
  error = msErrorGet(L);
  message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL && strstr(message, "OSError: open file: ") != NULL);
  MS_ASSERT_TRUE(message != NULL && strstr(message, strerror(ENOENT)) != NULL);

  MsObject* arbitrary = msNewInt(L, 5000);
  MS_ASSERT_TRUE(arbitrary != NULL);
  msRootPush(L, arbitrary);
  msRaise(L, arbitrary);
  msRootPop(L);
  msGCCollect(L);
  MS_ASSERT_TRUE(msErrorGet(L) == arbitrary);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  msCloseState(L);
}

#if defined(_MSC_VER) && !defined(__clang__)
#pragma warning(pop)
#endif

MS_TEST(cApi, gcControlsPreserveRootedLongStrings) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  char bytes[129];
  memset(bytes, 'x', 128);
  bytes[128] = '\0';
  MsObject* text = msNewStringN(L, bytes, 128);
  MS_ASSERT_TRUE(text != NULL);
  msRootPush(L, text);

  msGCDisable(L);
  msGCDisable(L);
  for (int i = 0; i < 16; ++i) {
    MS_ASSERT_TRUE(msNewStringN(L, bytes, 128) != NULL);
  }
  msGCCollect(L);
  MS_ASSERT_EQ(128, msStringLen(text));
  MS_ASSERT_TRUE(memcmp(msAsCString(L, text), bytes, 128) == 0);
  msGCEnable(L);
  msGCEnable(L);
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(cApi, scalarValues) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  MsObject* nil = msNewNil(L);
  MsObject* falseValue = msNewBool(L, false);
  MsObject* trueValue = msNewBool(L, true);
  MS_ASSERT_EQ(MS_TYPE_NIL, msTypeOf(nil));
  MS_ASSERT_EQ(MS_TYPE_NIL, msTypeOf(NULL));
  MS_ASSERT_EQ(MS_TYPE_BOOL, msTypeOf(falseValue));
  MS_ASSERT_EQ(MS_TYPE_BOOL, msTypeOf(trueValue));
  MS_ASSERT_TRUE(msIsNil(nil));
  MS_ASSERT_TRUE(msIsNil(NULL));
  MS_ASSERT_TRUE(!msIsNil(falseValue));
  MS_ASSERT_TRUE(!msAsBool(L, nil));
  MS_ASSERT_TRUE(!msAsBool(L, falseValue));
  MS_ASSERT_TRUE(msAsBool(L, trueValue));

  MsObject* integer = msNewInt(L, 5000);
  MS_ASSERT_TRUE(integer != NULL);
  msRootPush(L, integer);
  MsObject* floating = msNewFloat(L, 3.75);
  MS_ASSERT_TRUE(floating != NULL);
  msRootPush(L, floating);
  MsObject* string = msNewString(L, "truth");
  MS_ASSERT_TRUE(string != NULL);
  msRootPush(L, string);

  MS_ASSERT_EQ(MS_TYPE_INT, msTypeOf(integer));
  MS_ASSERT_EQ(MS_TYPE_FLOAT, msTypeOf(floating));
  MS_ASSERT_EQ(MS_TYPE_STR, msTypeOf(string));
  MS_ASSERT_EQ(5000, msAsInt(L, integer));
  MS_ASSERT_TRUE(msAsFloat(L, integer) == 5000.0);
  MS_ASSERT_EQ(3, msAsInt(L, floating));
  MS_ASSERT_TRUE(msAsFloat(L, floating) == 3.75);
  MS_ASSERT_TRUE(msAsBool(L, integer));
  MS_ASSERT_TRUE(msAsBool(L, floating));
  MS_ASSERT_TRUE(msAsBool(L, string));
  MS_ASSERT_EQ(5, msStringLen(string));
  MS_ASSERT_EQ(0, msStringLen(integer));
  MS_ASSERT_EQ(0, msStringLen(NULL));
  MS_ASSERT_TRUE(strcmp(msAsCString(L, string), "truth") == 0);

  MsObject* zeroInt = msNewInt(L, 0);
  msRootPush(L, zeroInt);
  MsObject* zeroFloat = msNewFloat(L, 0.0);
  MS_ASSERT_TRUE(zeroFloat != NULL);
  msRootPush(L, zeroFloat);
  MsObject* emptyString = msNewString(L, "");
  MS_ASSERT_TRUE(emptyString != NULL);
  msRootPush(L, emptyString);
  MS_ASSERT_TRUE(!msAsBool(L, zeroInt));
  MS_ASSERT_TRUE(!msAsBool(L, zeroFloat));
  MS_ASSERT_TRUE(!msAsBool(L, emptyString));

  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(cApi, instanceChecksFollowInheritance) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "class A { pass }\n"
      "class B < A { pass }\n"
      "class Sized {\n"
      "    func __len__(self) {\n"
      "        return 3\n"
      "    }\n"
      "}\n"
      "value := B()\n"
      "sized := Sized()\n"
      "intClass := type(1)\n"));
  MsObject* value = msGetGlobal(L, "value");
  MsObject* first = msGetGlobal(L, "A");
  MsObject* second = msGetGlobal(L, "B");
  MsObject* intClass = msGetGlobal(L, "intClass");
  MS_ASSERT_TRUE(msIsInstance(L, value, first));
  MS_ASSERT_TRUE(msIsInstance(L, value, second));
  MS_ASSERT_TRUE(!msIsInstance(L, value, intClass));
  MS_ASSERT_TRUE(msIsInstance(L, msNewInt(L, 1), intClass));
  MS_ASSERT_EQ(3, msLen(L, msGetGlobal(L, "sized")));
  MS_ASSERT_TRUE(!msIsInstance(L, value, msNewInt(L, 1)));
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msCloseState(L);
}

static void msTestAssertFloatIntRejected(MsState* L, double value) {
  MsObject* object = msNewFloat(L, value);
  MS_ASSERT_TRUE(object != NULL);
  msRootPush(L, object);
  MS_ASSERT_EQ(0, msAsInt(L, object));
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  msRootPop(L);
}

MS_TEST(cApi, conversionFailuresAndBounds) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  MsObject* integer = msNewInt(L, 7);
  msRootPush(L, integer);
  MS_ASSERT_TRUE(msAsCString(L, integer) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  MsObject* string = msNewString(L, "7");
  MS_ASSERT_TRUE(string != NULL);
  msRootPush(L, string);
  MS_ASSERT_EQ(0, msAsInt(L, string));
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(msAsFloat(L, string) == 0.0);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(!msAsBool(L, NULL));
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msAsFloat(L, NULL) == 0.0);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);

  MsObject* negative = msNewFloat(L, -3.75);
  MS_ASSERT_TRUE(negative != NULL);
  msRootPush(L, negative);
  MS_ASSERT_EQ(-3, msAsInt(L, negative));
  msRootPop(L);

  MsObject* minimum = msNewFloat(L, -9223372036854775808.0);
  MS_ASSERT_TRUE(minimum != NULL);
  msRootPush(L, minimum);
  MS_ASSERT_EQ(INT64_MIN, msAsInt(L, minimum));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  msRootPop(L);

  MsObject* belowMaximum = msNewFloat(L, 9223372036854774784.0);
  MS_ASSERT_TRUE(belowMaximum != NULL);
  msRootPush(L, belowMaximum);
  MS_ASSERT_EQ(9223372036854774784LL, msAsInt(L, belowMaximum));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  msRootPop(L);

  msTestAssertFloatIntRejected(L, 9223372036854775808.0);
  msTestAssertFloatIntRejected(L, -9223372036854777856.0);
  msTestAssertFloatIntRejected(L, NAN);
  msTestAssertFloatIntRejected(L, INFINITY);
  msTestAssertFloatIntRejected(L, -INFINITY);

  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(cApi, stringsAndConcatenation) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  MsObject* text = msNewStringN(L, "a\0b", 3);
  MS_ASSERT_TRUE(text != NULL);
  MS_ASSERT_EQ(MS_TYPE_STR, msTypeOf(text));
  MS_ASSERT_EQ(3, msStringLen(text));
  MS_ASSERT_EQ(3, msLen(L, text));
  msRootPush(L, text);
  MsObject* suffix = msNewString(L, "c");
  MS_ASSERT_TRUE(suffix != NULL);
  msRootPush(L, suffix);
  MsObject* joined = msStrConcat(L, text, suffix);
  MS_ASSERT_TRUE(joined != NULL);
  msRootPush(L, joined);
  MS_ASSERT_EQ(4, msStringLen(joined));
  MS_ASSERT_EQ(4, msLen(L, joined));
  MS_ASSERT_TRUE(memcmp(msAsCString(L, joined), "a\0bc", 4) == 0);
  MS_ASSERT_TRUE(msAsCString(L, joined)[4] == '\0');

  MsObject* integer = msNewInt(L, 1);
  msRootPush(L, integer);
  MS_ASSERT_TRUE(msStrConcat(L, text, integer) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(msStrConcat(L, NULL, suffix) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);

  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

static void msCApiAssertErrorPrefix(MsState* L, const char* prefix) {
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL);
  if (message != NULL) {
    MS_ASSERT_TRUE(strncmp(message, prefix, strlen(prefix)) == 0);
  }
}

MS_TEST(cApi, listOperations) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  MsObject* list = msNewList(L, 0);
  MS_ASSERT_TRUE(list != NULL);
  msRootPush(L, list);
  MS_ASSERT_EQ(MS_TYPE_LIST, msTypeOf(list));
  MS_ASSERT_EQ(0, msLen(L, list));
  MS_ASSERT_TRUE(!msAsBool(L, list));

  MsObject* one = msNewInt(L, 1);
  msRootPush(L, one);
  msListAppend(L, list, one);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MsObject* two = msNewInt(L, 2);
  msRootPush(L, two);
  msListAppend(L, list, two);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MsObject* three = msNewInt(L, 3);
  msRootPush(L, three);
  msListSet(L, list, -1, three);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MsObject* four = msNewInt(L, 4);
  msRootPush(L, four);
  msListAppend(L, list, four);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  MS_ASSERT_EQ(3, msLen(L, list));
  MS_ASSERT_TRUE(msAsBool(L, list));
  MS_ASSERT_EQ(1, msAsInt(L, msListGet(L, list, 0)));
  MS_ASSERT_EQ(3, msAsInt(L, msListGet(L, list, 1)));
  MS_ASSERT_EQ(4, msAsInt(L, msListGet(L, list, 2)));
  MS_ASSERT_EQ(4, msAsInt(L, msListGet(L, list, -1)));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  MS_ASSERT_TRUE(msListGet(L, list, 3) == NULL);
  msCApiAssertErrorPrefix(L, "IndexError: ");
  msListSet(L, list, 3, one);
  msCApiAssertErrorPrefix(L, "IndexError: ");
  MS_ASSERT_TRUE(msListGet(L, one, 0) == NULL);
  msCApiAssertErrorPrefix(L, "TypeError: ");
  msListSet(L, one, 0, two);
  msCApiAssertErrorPrefix(L, "TypeError: ");
  msListAppend(L, one, two);
  msCApiAssertErrorPrefix(L, "TypeError: ");

  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(cApi, dictOperations) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);

  MsObject* dict = msNewDict(L);
  MS_ASSERT_TRUE(dict != NULL);
  msRootPush(L, dict);
  MS_ASSERT_EQ(MS_TYPE_DICT, msTypeOf(dict));
  MS_ASSERT_EQ(0, msLen(L, dict));
  MS_ASSERT_TRUE(!msAsBool(L, dict));

  MsObject* key = msNewString(L, "answer");
  MS_ASSERT_TRUE(key != NULL);
  msRootPush(L, key);
  MsObject* value = msNewInt(L, 42);
  msRootPush(L, value);
  msDictSet(L, dict, key, value);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(msDictContains(L, dict, key));
  MS_ASSERT_EQ(42, msAsInt(L, msDictGet(L, dict, key)));
  MS_ASSERT_EQ(1, msLen(L, dict));
  MS_ASSERT_TRUE(msAsBool(L, dict));

  MsObject* missing = msNewString(L, "missing");
  MS_ASSERT_TRUE(missing != NULL);
  msRootPush(L, missing);
  MS_ASSERT_TRUE(!msDictContains(L, dict, missing));
  MsObject* absent = msDictGet(L, dict, missing);
  MS_ASSERT_TRUE(msIsNil(absent));
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  msDictDelete(L, dict, key);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);
  MS_ASSERT_TRUE(!msDictContains(L, dict, key));
  MS_ASSERT_TRUE(msIsNil(msDictGet(L, dict, key)));
  MS_ASSERT_EQ(0, msLen(L, dict));
  msDictDelete(L, dict, key);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);

  MsObject* listKey = msNewList(L, 0);
  MS_ASSERT_TRUE(listKey != NULL);
  msRootPush(L, listKey);
  MS_ASSERT_TRUE(!msDictContains(L, dict, listKey));
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msDictGet(L, value, key) == NULL);
  MS_ASSERT_TRUE(msErrorGet(L) != NULL);
  MS_ASSERT_TRUE(msErrorGet(L) == NULL);

  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

static const char msCApiCallFixture[] =
    "func add(a, b) {\n"
    "    return a + b\n"
    "}\n"
    "\n"
    "func zero() {\n"
    "    return 42\n"
    "}\n"
    "\n"
    "func withDefault(value = 7) {\n"
    "    return value\n"
    "}\n"
    "\n"
    "class Counter {\n"
    "    func __init__(self, value) {\n"
    "        self.value = value\n"
    "    }\n"
    "\n"
    "    func increment(self, amount = 1) {\n"
    "        self.value += amount\n"
    "        return self.value\n"
    "    }\n"
    "}\n"
    "\n"
    "counter := Counter(10)\n";

MS_TEST(cApi, callScriptAndCFunctions) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, msCApiCallFixture));

  MsObject* callable = msGetGlobal(L, "add");
  msRootPush(L, callable);
  MsObject* args[2];
  args[0] = msNewInt(L, 20);
  msRootPush(L, args[0]);
  args[1] = msNewInt(L, 22);
  msRootPush(L, args[1]);
  MsObject* result = msCallObject(L, callable, 2, args);
  MS_ASSERT_TRUE(result != NULL);
  msRootPush(L, result);
  MS_ASSERT_EQ(42, msAsInt(L, result));
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);

  callable = msGetGlobal(L, "zero");
  msRootPush(L, callable);
  result = msCallObject(L, callable, 0, NULL);
  MS_ASSERT_TRUE(result != NULL);
  msRootPush(L, result);
  MS_ASSERT_EQ(42, msAsInt(L, result));
  msRootPop(L);
  msRootPop(L);

  callable = msGetGlobal(L, "withDefault");
  msRootPush(L, callable);
  result = msCallObject(L, callable, 0, NULL);
  MS_ASSERT_TRUE(result != NULL);
  msRootPush(L, result);
  MS_ASSERT_EQ(7, msAsInt(L, result));
  msRootPop(L);
  msRootPop(L);

  callable = msGetGlobal(L, "abs");
  msRootPush(L, callable);
  MsObject* negative = msNewInt(L, -5);
  msRootPush(L, negative);
  result = msCallObject(L, callable, 1, &negative);
  MS_ASSERT_TRUE(result != NULL);
  msRootPush(L, result);
  MS_ASSERT_EQ(5, msAsInt(L, result));
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  msCloseState(L);
}

MS_TEST(cApi, callMethodsAndAccessAttributes) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalString(L, msCApiCallFixture));

  MsObject* counter = msGetGlobal(L, "counter");
  msRootPush(L, counter);
  MsObject* result = msCallMethod(L, counter, "increment", 0, NULL);
  MS_ASSERT_TRUE(result != NULL);
  msRootPush(L, result);
  MS_ASSERT_EQ(11, msAsInt(L, result));

  MsObject* amount = msNewInt(L, 5);
  msRootPush(L, amount);
  MsObject* secondResult = msCallMethod(L, counter, "increment", 1, &amount);
  MS_ASSERT_TRUE(secondResult != NULL);
  msRootPush(L, secondResult);
  MS_ASSERT_EQ(16, msAsInt(L, secondResult));

  MsObject* value = msGetAttr(L, counter, "value");
  MS_ASSERT_TRUE(value != NULL);
  msRootPush(L, value);
  MS_ASSERT_EQ(16, msAsInt(L, value));
  MS_ASSERT_TRUE(msHasAttr(L, counter, "value"));

  MsObject* replacement = msNewInt(L, 40);
  msRootPush(L, replacement);
  msSetAttr(L, counter, "value", replacement);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MsObject* updated = msGetAttr(L, counter, "value");
  MS_ASSERT_TRUE(updated != NULL);
  msRootPush(L, updated);
  MS_ASSERT_EQ(40, msAsInt(L, updated));

  msDelAttr(L, counter, "value");
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_TRUE(!msHasAttr(L, counter, "value"));
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_TRUE(msGetAttr(L, counter, "value") == NULL);
  msCApiAssertErrorPrefix(L, "AttributeError: ");
  msDelAttr(L, counter, "value");
  msCApiAssertErrorPrefix(L, "AttributeError: ");

  MS_ASSERT_TRUE(msCallMethod(L, counter, "missing", 0, NULL) == NULL);
  msCApiAssertErrorPrefix(L, "AttributeError: ");
  msSetAttr(L, counter, "notCallable", replacement);
  MS_ASSERT_TRUE(msCallMethod(L, counter, "notCallable", 0, NULL) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  MS_ASSERT_TRUE(msCallMethod(L, counter, "increment", 1, NULL) == NULL);
  MsObject* callError = msErrorGet(L);
  MS_ASSERT_TRUE(callError != NULL);
  const char* callMessage = msAsCString(L, callError);
  MS_ASSERT_TRUE(callMessage != NULL);
  MS_ASSERT_TRUE(strcmp(
      callMessage, "TypeError: msCallMethod() argv must not be null when arguments are present") == 0);
  MS_ASSERT_TRUE(msCallObject(L, replacement, 0, NULL) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);

  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
}

struct MsEmbedPayload {
  int64_t value;
  int* finalizeCount;
  long double alignment;
};

static MsObject* msEmbedTypeInit(MsState* L, int64_t argc, MsObject** argv) {
  if (argc != 2 || msTypeOf(argv[1]) != MS_TYPE_INT) {
    msRaiseTypeError(L, "EmbedType() requires one int");
    return NULL;
  }
  struct MsEmbedPayload* payload = (struct MsEmbedPayload*)msCInstanceData(argv[0]);
  if (payload->alignment != 0.0) {
    msRaiseRuntimeError(L, "EmbedType() payload was not zero initialized");
    return NULL;
  }
  payload->value = msAsInt(L, argv[1]);
  payload->alignment = (long double)payload->value;
  if (payload->value < 0) {
    msRaiseValueError(L, "EmbedType() value must be non-negative");
    return NULL;
  }
  return argv[0];
}

static void msEmbedTypeFinalize(MsObject* instance) {
  struct MsEmbedPayload* payload = (struct MsEmbedPayload*)msCInstanceData(instance);
  if (payload->finalizeCount != NULL) {
    ++*payload->finalizeCount;
  }
}

static MsObject* msEmbedTypeToString(MsState* L, MsObject* instance) {
  const struct MsEmbedPayload* payload = (const struct MsEmbedPayload*)msCInstanceData(instance);
  char text[64];
  int len = snprintf(text, sizeof(text), "EmbedType(%lld)", (long long)payload->value);
  if (len < 0 || (size_t)len >= sizeof(text)) {
    msRaiseRuntimeError(L, "EmbedType() representation failed");
    return NULL;
  }
  return msNewStringN(L, text, (size_t)len);
}

MS_TEST(cApi, customTypeLifecycleAndAlignment) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  const MsTypeDef collision = {
    .name = "StringBuilder",
    .instanceSize = 1,
  };
  MS_ASSERT_TRUE(msDefineType(L, &collision) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);

  const MsTypeDef definition = {
    .name = "EmbedType",
    .instanceSize = sizeof(struct MsEmbedPayload),
    .init = msEmbedTypeInit,
    .finalize = msEmbedTypeFinalize,
    .toString = msEmbedTypeToString,
  };
  MsObject* type = msDefineType(L, &definition);
  MS_ASSERT_TRUE(type != NULL);
  msRootPush(L, type);
  msSetGlobal(L, "EmbedType", type);

  MsObject* arg = msNewInt(L, 42);
  msRootPush(L, arg);
  MsObject* instance = msCallObject(L, type, 1, &arg);
  MS_ASSERT_TRUE(instance != NULL);
  msRootPush(L, instance);
  MS_ASSERT_EQ(MS_TYPE_INSTANCE, msTypeOf(instance));
  struct MsEmbedPayload* payload = (struct MsEmbedPayload*)msCInstanceData(instance);
  MS_ASSERT_TRUE(payload != NULL);
  MS_ASSERT_EQ(42, payload->value);
  MS_ASSERT_TRUE((uintptr_t)payload % alignof(struct MsEmbedPayload) == 0);
  MS_ASSERT_TRUE(((uintptr_t)payload - (uintptr_t)instance) % 16 == 0);
  int finalizeCount = 0;
  payload->finalizeCount = &finalizeCount;
  msSetGlobal(L, "temporaryEmbedded", instance);
  msRootPop(L);
  msRootPop(L);
  msSetGlobal(L, "temporaryEmbedded", msNewNil(L));
  msGCCollect(L);
  MS_ASSERT_EQ(1, finalizeCount);

  arg = msNewInt(L, -1);
  msRootPush(L, arg);
  MS_ASSERT_TRUE(msCallObject(L, type, 1, &arg) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msRootPop(L);
  msErrorClear(L);

  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "scriptEmbedded := EmbedType(7)\n"
      "assert(str(scriptEmbedded) == \"EmbedType(7)\")\n"));
  instance = msGetGlobal(L, "scriptEmbedded");
  payload = (struct MsEmbedPayload*)msCInstanceData(instance);
  payload->finalizeCount = &finalizeCount;
  msSetGlobal(L, "scriptEmbedded", msNewNil(L));
  msGCCollect(L);
  MS_ASSERT_EQ(2, finalizeCount);

  arg = msNewInt(L, 9);
  msRootPush(L, arg);
  instance = msCallObject(L, type, 1, &arg);
  MS_ASSERT_TRUE(instance != NULL);
  msRootPush(L, instance);
  payload = (struct MsEmbedPayload*)msCInstanceData(instance);
  payload->finalizeCount = &finalizeCount;
  msSetGlobal(L, "liveEmbedded", instance);
  msRootPop(L);
  msRootPop(L);
  msRootPop(L);
  msCloseState(L);
  MS_ASSERT_EQ(3, finalizeCount);
}

MS_TEST(cApi, callableAndClassTypeTags) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_OK, msEvalString(L,
      "func f() { return nil }\n"
      "class C { func m(self) { return nil } }\n"
      "instance := C()\n"
      "bound := instance.m\n"
      "intClass := type(1)\n"));
  MS_ASSERT_EQ(MS_TYPE_FUNCTION, msTypeOf(msGetGlobal(L, "f")));
  MS_ASSERT_EQ(MS_TYPE_C_FUNCTION, msTypeOf(msGetGlobal(L, "print")));
  MS_ASSERT_EQ(MS_TYPE_CLASS, msTypeOf(msGetGlobal(L, "C")));
  MS_ASSERT_EQ(MS_TYPE_CLASS, msTypeOf(msGetGlobal(L, "intClass")));
  MS_ASSERT_EQ(MS_TYPE_INSTANCE, msTypeOf(msGetGlobal(L, "instance")));
  MS_ASSERT_EQ(MS_TYPE_FUNCTION, msTypeOf(msGetGlobal(L, "bound")));
  msCloseState(L);
}

MS_TEST(cApi, nullArguments) {
  MS_ASSERT_TRUE(!msErrorOccurred(NULL));
  MS_ASSERT_TRUE(msErrorGet(NULL) == NULL);
  msErrorClear(NULL);
  msRaise(NULL, NULL);
  msRaiseTypeError(NULL, "ignored");
  msRaiseValueError(NULL, "ignored");
  msRaiseRuntimeError(NULL, "ignored");
  msRaiseOSError(NULL, ENOENT, "ignored");
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(NULL, ""));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(NULL, "", "null.ms"));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalFile(NULL, "null.ms"));
  MS_ASSERT_TRUE(msNewNil(NULL) == NULL);
  MS_ASSERT_TRUE(msNewBool(NULL, true) == NULL);
  MS_ASSERT_TRUE(msNewInt(NULL, 1) == NULL);
  MS_ASSERT_TRUE(msNewFloat(NULL, 1.0) == NULL);
  MS_ASSERT_TRUE(msNewString(NULL, "text") == NULL);
  MS_ASSERT_TRUE(msNewStringN(NULL, "text", 4) == NULL);
  MS_ASSERT_TRUE(msNewList(NULL, 0) == NULL);
  MS_ASSERT_TRUE(msNewDict(NULL) == NULL);

  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(L, NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, NULL, "null.ms"));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "", NULL));
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalFile(L, NULL));
  msErrorClear(L);
  MS_ASSERT_TRUE(msNewString(L, NULL) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  MS_ASSERT_TRUE(msNewStringN(L, NULL, 1) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  MS_ASSERT_TRUE(msNewStringN(L, NULL, 0) != NULL);
  MS_ASSERT_TRUE(msNewList(L, -1) == NULL);
  MS_ASSERT_TRUE(msErrorOccurred(L));
  msErrorClear(L);
  msRaise(L, NULL);
  MS_ASSERT_TRUE(!msErrorOccurred(L));
  MS_ASSERT_TRUE(msGetGlobal(NULL, "name") == NULL);
  MS_ASSERT_TRUE(msGetGlobal(L, NULL) == NULL);
  msSetGlobal(L, NULL, msNewNil(L));
  msSetGlobal(L, "name", NULL);
  msRootPush(NULL, NULL);
  msRootPop(NULL);
  msGCDisable(NULL);
  msGCEnable(NULL);
  msGCCollect(NULL);
  msCloseState(L);
}

MS_TEST(cApi, cTypeCannotBeUsedAsExceptionClass) {
  MsState* L = msNewState();
  MS_ASSERT_TRUE(L != NULL);
  const MsTypeDef definition = {
    .name = "NativeType",
    .instanceSize = 1,
  };
  MsObject* type = msDefineType(L, &definition);
  MS_ASSERT_TRUE(type != NULL);
  msRootPush(L, type);
  msSetGlobal(L, "NativeType", type);
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalString(L, "raise NativeType\n"));
  MS_ASSERT_TRUE(msErrorOccurred(L));
  MS_ASSERT_TRUE(msIsInstance(L, msErrorGet(L), msGetGlobal(L, "TypeError")));
  msRootPop(L);
  msCloseState(L);
}

MS_TEST(cApi, exceptionFormattingAndLegacyMessagesSurviveGc) {
  MsConfig config = {.gcThresholdBytes = 1};
  MsState* L = msNewStateWithConfig(&config);
  MS_ASSERT_TRUE(L != NULL);
  if (L == NULL) {
    return;
  }
  MS_ASSERT_EQ(MS_ERROR_RUNTIME, msEvalStringAs(L, "raise ValueError(\"rooted\")\n", "rooted.ms"));
  MsObject* error = msErrorGet(L);
  MS_ASSERT_TRUE(error != NULL);
  const char* message = msAsCString(L, error);
  MS_ASSERT_TRUE(message != NULL);
  if (message != NULL) {
    MS_ASSERT_EQ(0, strcmp(message, "ValueError: rooted"));
  }

  const char* source =
      "try {\n"
      "    assert(false, \"a long legacy assertion message that cannot be interned by the runtime\")\n"
      "} except AssertionError as e {\n"
      "    assert(e.message == \"a long legacy assertion message that cannot be interned by the runtime\")\n"
      "}\n";
  MS_ASSERT_EQ(MS_OK, msEvalStringAs(L, source, "legacy-gc.ms"));
  msCloseState(L);
}

static const MsTestCase msTestCases[] = {
  {"cApi.publicSurfaceAndLifecycle", testcApipublicSurfaceAndLifecycle},
  {"cApi.evalAndGlobals", testcApievalAndGlobals},
  {"cApi.syntaxAndRuntimeResults", testcApisyntaxAndRuntimeResults},
  {"cApi.errorHelpersAndArbitraryObjects", testcApierrorHelpersAndArbitraryObjects},
  {"cApi.gcControlsPreserveRootedLongStrings", testcApigcControlsPreserveRootedLongStrings},
  {"cApi.scalarValues", testcApiscalarValues},
  {"cApi.instanceChecksFollowInheritance", testcApiinstanceChecksFollowInheritance},
  {"cApi.conversionFailuresAndBounds", testcApiconversionFailuresAndBounds},
  {"cApi.stringsAndConcatenation", testcApistringsAndConcatenation},
  {"cApi.listOperations", testcApilistOperations},
  {"cApi.dictOperations", testcApidictOperations},
  {"cApi.callScriptAndCFunctions", testcApicallScriptAndCFunctions},
  {"cApi.callMethodsAndAccessAttributes", testcApicallMethodsAndAccessAttributes},
  {"cApi.customTypeLifecycleAndAlignment", testcApicustomTypeLifecycleAndAlignment},
  {"cApi.callableAndClassTypeTags", testcApicallableAndClassTypeTags},
  {"cApi.nullArguments", testcApinullArguments},
  {"cApi.cTypeCannotBeUsedAsExceptionClass", testcApicTypeCannotBeUsedAsExceptionClass},
  {"cApi.exceptionFormattingAndLegacyMessagesSurviveGc",
      testcApiexceptionFormattingAndLegacyMessagesSurviveGc},
};

MS_TEST_MAIN(msTestCases)
