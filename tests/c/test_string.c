#include "object/ms_string.h"

#include <stdio.h>
#include <string.h>

#include "core/ms_memory.h"
#include "ms_test.h"
#include "vm/ms_state_internal.h"

static void msTestHeapBootstrap(MsState* L) {
  memset(L, 0, sizeof(*L));
  msGcInit(&L->gc);
  struct MsHeap* heap = &L->heap;
  heap->state = L;
  heap->internSlots = (struct MsString**)msAlloc(MS_STRING_INTERN_INITIAL_CAP
                                                 * sizeof(*heap->internSlots));
  MS_ASSERT_TRUE(heap->internSlots != NULL);
  heap->internCap = MS_STRING_INTERN_INITIAL_CAP;
  memset(heap->internSlots, 0, heap->internCap * sizeof(*heap->internSlots));
}

static void msTestAssertNoLeaks(void) {
  struct MsMemStats stats;
  msMemGetStats(&stats);
  MS_ASSERT_EQ(0, (long long)stats.liveBlocks);
}

MS_TEST(string, newRoundtrip) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* s = msStringNew(&L.heap, "hello", 5);
  MS_ASSERT_TRUE(s != NULL);
  MS_ASSERT_EQ(5, (long long)msStringByteLen(s));
  MS_ASSERT_TRUE(strcmp(msStringData(s), "hello") == 0);
  MS_ASSERT_EQ('\0', msStringData(s)[5]);
  MS_ASSERT_EQ(MS_TYPE_STRING, s->header.tag);
  MS_ASSERT_TRUE(s->header.type == &L.heap.types[MS_TYPE_STRING]);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, fromCStrMatchesNew) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* a = msStringFromCStr(&L.heap, "mslang");
  struct MsString* b = msStringNew(&L.heap, "mslang", 6);
  MS_ASSERT_TRUE(a == b);                        // same content, same interned pointer
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, emptyStringInterned) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* a = msStringNew(&L.heap, NULL, 0);   // NULL data + 0 len == empty
  struct MsString* b = msStringFromCStr(&L.heap, "");
  MS_ASSERT_TRUE(a == b);
  MS_ASSERT_EQ(0, (long long)msStringByteLen(a));
  MS_ASSERT_EQ('\0', msStringData(a)[0]);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, oversizedLengthReturnsNullBeforeReadingData) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* s = msStringNew(&L.heap, "x", SIZE_MAX);
  MS_ASSERT_TRUE(s == NULL);
  MS_ASSERT_EQ(0, (long long)L.heap.internLen);
  MS_ASSERT_EQ(0, (long long)L.gc.objectCount);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, fnv1aGoldenVectors) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* hello = msStringFromCStr(&L.heap, "hello");
  struct MsString* empty = msStringFromCStr(&L.heap, "");
  MS_ASSERT_EQ(0x4f9f2cab, (long long)msStringHash(hello));   // FNV-1a-32("hello")
  MS_ASSERT_EQ(2166136261, (long long)msStringHash(empty));   // offset basis
  struct MsString* hello2 = msStringNew(&L.heap, "hello", 5);
  MS_ASSERT_EQ((long long)msStringHash(hello), (long long)msStringHash(hello2));
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, shortStringsInterned) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* a = msStringNew(&L.heap, "short", 5);
  struct MsString* b = msStringNew(&L.heap, "short", 5);
  MS_ASSERT_TRUE(a == b);
  // Multibyte UTF-8 content ("e" + combining sequences are fine raw bytes here).
  struct MsString* u1 = msStringNew(&L.heap, "\xc3\xa9\xc3\xa8", 4);
  struct MsString* u2 = msStringNew(&L.heap, "\xc3\xa9\xc3\xa8", 4);
  MS_ASSERT_TRUE(u1 == u2);
  MS_ASSERT_EQ(4, (long long)msStringByteLen(u1));
  // Embedded NUL is content, addressed by length.
  struct MsString* n1 = msStringNew(&L.heap, "a\0b", 3);
  struct MsString* n2 = msStringNew(&L.heap, "a\0b", 3);
  MS_ASSERT_TRUE(n1 == n2);
  MS_ASSERT_EQ(3, (long long)msStringByteLen(n1));
  MS_ASSERT_EQ('\0', msStringData(n1)[1]);
  MS_ASSERT_TRUE(!msStringEquals(n1, msStringFromCStr(&L.heap, "a")));
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, longStringsNotInterned) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  char buf33[34];
  memset(buf33, 'x', 33);
  buf33[33] = '\0';
  struct MsString* a = msStringNew(&L.heap, buf33, 33);
  struct MsString* b = msStringNew(&L.heap, buf33, 33);
  MS_ASSERT_TRUE(a != b);                        // 33 > 32: fresh allocation each time
  MS_ASSERT_TRUE(msStringEquals(a, b));
  MS_ASSERT_EQ(2, (long long)L.gc.objectCount);
  MS_ASSERT_EQ(0, (long long)L.heap.internLen);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, shortMaxBoundary) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  char buf32[33];
  memset(buf32, 'y', 32);
  buf32[32] = '\0';
  struct MsString* a = msStringNew(&L.heap, buf32, 32);
  struct MsString* b = msStringNew(&L.heap, buf32, 32);
  MS_ASSERT_TRUE(a == b);                        // exactly 32: still interned
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, prefixNotEqual) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* ab = msStringFromCStr(&L.heap, "ab");
  struct MsString* abc = msStringFromCStr(&L.heap, "abc");
  MS_ASSERT_TRUE(!msStringEquals(ab, abc));
  MS_ASSERT_TRUE(!msStringEquals(abc, ab));
  MS_ASSERT_TRUE(msStringEquals(ab, ab));
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, internGrowthKeepsHits) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* ptrs[200];
  char buf[16];
  for (int i = 0; i < 200; ++i) {
    snprintf(buf, sizeof(buf), "k%d", i);
    ptrs[i] = msStringFromCStr(&L.heap, buf);
    MS_ASSERT_TRUE(ptrs[i] != NULL);
  }
  // Load factor 0.75 with doubling: 64 -> 128 -> 256 -> 512 for 200 entries.
  MS_ASSERT_EQ(200, (long long)L.heap.internLen);
  MS_ASSERT_EQ(512, (long long)L.heap.internCap);
  for (int i = 0; i < 200; ++i) {
    snprintf(buf, sizeof(buf), "k%d", i);
    MS_ASSERT_TRUE(msStringFromCStr(&L.heap, buf) == ptrs[i]);   // still hits after rehash
  }
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, newOomReturnsNull) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  msMemSetFailAfter(0);
  struct MsString* s = msStringFromCStr(&L.heap, "oom-target");
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(s == NULL);
  MS_ASSERT_EQ(0, (long long)L.heap.internLen);
  MS_ASSERT_EQ(0, (long long)L.gc.objectCount);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, internGrowOomReturnsNull) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  char buf[16];
  for (int i = 0; i < 48; ++i) {                 // fill to the 0.75 load edge of 64 buckets
    snprintf(buf, sizeof(buf), "s%d", i);
    MS_ASSERT_TRUE(msStringFromCStr(&L.heap, buf) != NULL);
  }
  MS_ASSERT_EQ(64, (long long)L.heap.internCap);
  msMemSetFailAfter(0);                          // the rehash bucket allocation fails
  struct MsString* s = msStringFromCStr(&L.heap, "s48");
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(s == NULL);
  MS_ASSERT_EQ(48, (long long)L.heap.internLen);
  MS_ASSERT_EQ(64, (long long)L.heap.internCap);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, longStringNewOomReturnsNull) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  char buf[41];
  memset(buf, 'x', 40);
  buf[40] = '\0';
  msMemSetFailAfter(0);
  struct MsString* s = msStringNew(&L.heap, buf, 40);
  msMemSetFailAfter(-1);
  MS_ASSERT_TRUE(s == NULL);
  MS_ASSERT_EQ(0, (long long)L.gc.objectCount);
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

MS_TEST(string, freeInternedStringKeepsTableConsistent) {
  msMemResetStats();
  MsState L;
  msTestHeapBootstrap(&L);
  struct MsString* ptrs[50];
  char buf[16];
  for (int i = 0; i < 50; ++i) {
    snprintf(buf, sizeof(buf), "f%d", i);
    ptrs[i] = msStringFromCStr(&L.heap, buf);
    MS_ASSERT_TRUE(ptrs[i] != NULL);
  }
  MS_ASSERT_EQ(50, (long long)L.heap.internLen);
  // Free every other interned string through the generic object-free API.
  for (int i = 0; i < 50; i += 2) {
    msObjectFree(&L.heap, (struct MsObject*)ptrs[i]);
  }
  MS_ASSERT_EQ(25, (long long)L.heap.internLen);
  MS_ASSERT_EQ(25, (long long)L.gc.objectCount);
  // Survivors must still hit by content, at the same pointer.
  for (int i = 1; i < 50; i += 2) {
    snprintf(buf, sizeof(buf), "f%d", i);
    MS_ASSERT_TRUE(msStringFromCStr(&L.heap, buf) == ptrs[i]);
  }
  // Re-creating a freed string allocates a fresh object and re-interns it.
  struct MsString* again = msStringFromCStr(&L.heap, "f0");
  MS_ASSERT_TRUE(again != NULL);
  MS_ASSERT_EQ(26, (long long)L.heap.internLen);
  MS_ASSERT_TRUE(msStringFromCStr(&L.heap, "f0") == again);
  // Long (non-interned) strings bypass the table entirely.
  char longBuf[41];
  memset(longBuf, 'q', 40);
  longBuf[40] = '\0';
  struct MsString* longStr = msStringNew(&L.heap, longBuf, 40);
  MS_ASSERT_TRUE(longStr != NULL);
  size_t internBefore = L.heap.internLen;
  size_t countBefore = L.gc.objectCount;
  msObjectFree(&L.heap, (struct MsObject*)longStr);
  MS_ASSERT_EQ((long long)internBefore, (long long)L.heap.internLen);
  MS_ASSERT_EQ((long long)(countBefore - 1), (long long)L.gc.objectCount);
  // Push past the 0.75 load factor so a rehash runs over the compacted table;
  // survivors must still hit at the same pointer afterwards.
  for (int i = 0; i < 100; ++i) {
    snprintf(buf, sizeof(buf), "g%d", i);
    MS_ASSERT_TRUE(msStringFromCStr(&L.heap, buf) != NULL);
  }
  MS_ASSERT_EQ(256, (long long)L.heap.internCap);
  for (int i = 1; i < 50; i += 2) {
    snprintf(buf, sizeof(buf), "f%d", i);
    MS_ASSERT_TRUE(msStringFromCStr(&L.heap, buf) == ptrs[i]);
  }
  msHeapDestroy(&L.heap);
  msTestAssertNoLeaks();
}

static const MsTestCase msTestCases[] = {
  {"string.newRoundtrip", teststringnewRoundtrip},
  {"string.fromCStrMatchesNew", teststringfromCStrMatchesNew},
  {"string.emptyStringInterned", teststringemptyStringInterned},
  {"string.oversizedLengthReturnsNullBeforeReadingData", teststringoversizedLengthReturnsNullBeforeReadingData},
  {"string.fnv1aGoldenVectors", teststringfnv1aGoldenVectors},
  {"string.shortStringsInterned", teststringshortStringsInterned},
  {"string.longStringsNotInterned", teststringlongStringsNotInterned},
  {"string.shortMaxBoundary", teststringshortMaxBoundary},
  {"string.prefixNotEqual", teststringprefixNotEqual},
  {"string.internGrowthKeepsHits", teststringinternGrowthKeepsHits},
  {"string.newOomReturnsNull", teststringnewOomReturnsNull},
  {"string.internGrowOomReturnsNull", teststringinternGrowOomReturnsNull},
  {"string.longStringNewOomReturnsNull", teststringlongStringNewOomReturnsNull},
  {"string.freeInternedStringKeepsTableConsistent", teststringfreeInternedStringKeepsTableConsistent},
};

MS_TEST_MAIN(msTestCases)
