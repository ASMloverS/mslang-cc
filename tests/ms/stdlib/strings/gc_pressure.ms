import "strings"

builder := strings.builder()
for i := 0; i < 2000; i++ {
    text := strings.toUpper("héllo　world")
    assert(text == "HÉLLO　WORLD")
    parts := strings.split(text, "　")
    assert(strings.join(parts, "·") == "HÉLLO·WORLD")
    assert(strings.replace(text, "L", "中", 2) == "HÉ中中O　WORLD")
    assert(strings.trimSpace(" 中　") == "中")
    assert(strings.padLeft("中", 3, "界") == "界界中")
    builder.write("ab")
}
assert(len(builder.toString()) == 4000)
assert(strings.toLower("HÉLLO") == "héllo")
assert(strings.builder().write("ok").toString() == "ok")
print("gc pressure ok")
