import "strings"

assert(strings.replace("aaa", "aa", "b") == "ba")
assert(strings.replace("aaa", "a", "b", 2) == "bba")
assert(strings.replace("abc", "x", "y") == "abc")
assert(strings.replace("a中", "", "-") == "-a-中-")
assert(strings.replace("a中", "", "-", 2) == "-a-中")
assert(strings.replace("abc", "a", "x", 0) == "abc")
assert(strings.replace("中文中", "中", "x") == "x文x")
assert(strings.replace("abc", "b", "中文") == "a中文c")
assert(strings.replace("", "", "x") == "x")
print("replace ok")
