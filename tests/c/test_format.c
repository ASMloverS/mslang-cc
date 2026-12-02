#include "object/ms_format.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "core/ms_common.h"
#include "ms_test.h"

MS_TEST(Format, PySpecDefaultsAndAlignment) {
  struct MsFormatSpec spec;
  size_t errAt = 99;
  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("", 0, &spec, &errAt));
  MS_ASSERT_EQ(' ', spec.fill);
  MS_ASSERT_EQ(0, spec.align);
  MS_ASSERT_EQ(0, spec.sign);
  MS_ASSERT_TRUE(!spec.alternate);
  MS_ASSERT_TRUE(!spec.zeroPad);
  MS_ASSERT_EQ(-1, spec.width);
  MS_ASSERT_EQ(-1, spec.precision);
  MS_ASSERT_EQ(0, spec.type);

  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("<", 1, &spec, &errAt));
  MS_ASSERT_EQ(' ', spec.fill);
  MS_ASSERT_EQ('<', spec.align);
  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("*>06d", 5, &spec, &errAt));
  MS_ASSERT_EQ('*', spec.fill);
  MS_ASSERT_EQ('>', spec.align);
  MS_ASSERT_TRUE(spec.zeroPad);
  MS_ASSERT_EQ(6, spec.width);
  MS_ASSERT_EQ('d', spec.type);
  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("00", 2, &spec, &errAt));
  MS_ASSERT_TRUE(spec.zeroPad);
  MS_ASSERT_EQ(0, spec.width);
}

MS_TEST(Format, PySpecFullUnicodeFill) {
  static const char text[] = "\xe4\xb8\xad>+#08.2f";
  struct MsFormatSpec spec;
  size_t errAt = 0;
  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec(text, sizeof(text) - 1, &spec, &errAt));
  MS_ASSERT_EQ((uint32_t)0x4e2d, spec.fill);
  MS_ASSERT_EQ('>', spec.align);
  MS_ASSERT_EQ('+', spec.sign);
  MS_ASSERT_TRUE(spec.alternate);
  MS_ASSERT_TRUE(spec.zeroPad);
  MS_ASSERT_EQ(8, spec.width);
  MS_ASSERT_EQ(2, spec.precision);
  MS_ASSERT_EQ('f', spec.type);

  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("{>3", 3, &spec, &errAt));
  MS_ASSERT_EQ('{', spec.fill);
  MS_ASSERT_EQ(MS_OK, msFormatParsePySpec("}>3", 3, &spec, &errAt));
  MS_ASSERT_EQ('}', spec.fill);
}

MS_TEST(Format, PySpecAllTypesAndSigns) {
  static const char types[] = "sdboxXeEfFgG%";
  for (size_t i = 0; i < sizeof(types) - 1; ++i) {
    struct MsFormatSpec spec;
    size_t errAt = 0;
    MS_ASSERT_EQ(MS_OK, msFormatParsePySpec(&types[i], 1, &spec, &errAt));
    MS_ASSERT_EQ(types[i], spec.type);
  }
  static const char signs[] = "+- ";
  for (size_t i = 0; i < sizeof(signs) - 1; ++i) {
    char text[] = {signs[i], 'd', '\0'};
    struct MsFormatSpec spec;
    size_t errAt = 0;
    MS_ASSERT_EQ(MS_OK, msFormatParsePySpec(text, 2, &spec, &errAt));
    MS_ASSERT_EQ(signs[i], spec.sign);
    MS_ASSERT_EQ('d', spec.type);
  }
}

MS_TEST(Format, PySpecRejectsInvalidInput) {
  static const struct {
    const char* text;
    size_t errAt;
  } cases[] = {
    {"zz", 0},
    {".", 1},
    {".x", 1},
    {"2147483648d", 0},
    {".2147483648f", 1},
    {",d", 0},
    {"_d", 0},
    {"n", 0},
    {"c", 0},
    {"<q", 1},
    {"<<3", 1},
    {"\xff>3", 0},
  };
  for (size_t i = 0; i < MS_ARRAY_LEN(cases); ++i) {
    struct MsFormatSpec spec;
    size_t errAt = 99;
    MsResult result = msFormatParsePySpec(cases[i].text, strlen(cases[i].text), &spec, &errAt);
    if (result != MS_ERROR_SYNTAX || errAt != cases[i].errAt) {
      printf("invalid-input case %zu: result %d, errAt %zu\n", i, result, errAt);
    }
    MS_ASSERT_EQ(MS_ERROR_SYNTAX, result);
    MS_ASSERT_EQ(cases[i].errAt, errAt);
  }
}

static const MsTestCase msTestCases[] = {
    {"Format.PySpecDefaultsAndAlignment", testFormatPySpecDefaultsAndAlignment},
    {"Format.PySpecFullUnicodeFill", testFormatPySpecFullUnicodeFill},
    {"Format.PySpecAllTypesAndSigns", testFormatPySpecAllTypesAndSigns},
    {"Format.PySpecRejectsInvalidInput", testFormatPySpecRejectsInvalidInput},
};

MS_TEST_MAIN(msTestCases)
