import "strings"

assert(strings.repeat("中", 3) == "中中中")
assert(strings.repeat("abc", 0) == "")
assert(strings.repeat("", 5) == "")
assert(strings.padLeft("中", 3, "界") == "界界中")
assert(strings.padRight("中", 3) == "中  ")
assert(strings.padLeft("abc", 5) == "  abc")
assert(strings.padRight("abc", 5, "中") == "abc中中")
assert(strings.padLeft("abc", 2) == "abc")
assert(strings.padRight("abc", -1) == "abc")
print("pad repeat ok")
