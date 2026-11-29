import "strings"

assert(strings.__name__ == "strings")
assert(strings.__doc__ == "UTF-8 string utilities")
names := [
    "toUpper", "toLower", "title", "split", "splitN", "fields", "join",
    "contains", "hasPrefix", "hasSuffix", "indexOf", "lastIndexOf", "count",
    "replace", "trimSpace", "trim", "trimPrefix", "trimSuffix", "repeat",
    "padLeft", "padRight", "builder",
]
for i := 0; i < len(names); i++ {
    assert(hasattr(strings, names[i]))
}
print("module ok")
