import "strings"

text := "héllo　wORLD"
parts := ["héllo", "wORLD"]
assert(strings.toUpper(text) == text.toUpper())
assert(strings.toLower(text) == text.toLower())
assert(strings.split(text, "　") == text.split("　"))
assert(strings.join(parts, "·") == "·".join(parts))
assert(strings.contains(text, "llo") == text.contains("llo"))
assert(strings.hasPrefix(text, "hé") == text.hasPrefix("hé"))
assert(strings.hasSuffix(text, "RLD") == text.hasSuffix("RLD"))
assert(strings.replace(text, "l", "L") == text.replace("l", "L"))
assert(strings.trimSpace(" 中　") == " 中　".trimSpace())
assert(strings.indexOf(text, "wORLD") == text.indexOf("wORLD"))
assert(strings.indexOf(text, "") == text.indexOf(""))
assert(strings.split("a中", "") == "a中".split(""))
assert(strings.join([], "·") == "·".join([]))
assert("abc".len() == 3)
assert("中文".len() == 2)
print("parity ok")
