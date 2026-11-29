import "strings"

assert(strings.toUpper("héllo Grüße 中文") == "HÉLLO GRÜßE 中文")
assert(strings.toLower("HÉLLO World") == "héllo world")
assert(strings.toUpper("") == "")
assert(strings.toLower("") == "")
assert(strings.toUpper("abc") == "ABC")
assert(strings.toLower("XYZ") == "xyz")
assert(strings.toUpper("ǰ") == "ǰ")
assert(strings.title("héllo　wORLD  foo-bar") == "Héllo　World  Foo-bar")
assert(strings.title("  hELLO\twORLD\n") == "  Hello\tWorld\n")
assert(strings.title("中文 ＡＢＣ") == "中文 Ａｂｃ")
assert(strings.title("") == "")
print("case ok")
