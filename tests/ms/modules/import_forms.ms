import "strings"
import "strings" as text
from "strings" import split, toUpper
from "strings" import (
    contains,
    replace,
)

assert(strings.toUpper("a") == "A")
assert(text.toLower("B") == "b")
assert(toUpper("c") == "C")
assert(split("a,b", ",") == ["a", "b"])
assert(contains("abc", "b"))
assert(replace("aba", "a", "x") == "xbx")

func localImport() {
    import "strings" as localText
    from "strings" import trimSpace
    assert(localText.toUpper("d") == "D")
    return trimSpace("  ok  ")
}

assert(localImport() == "ok")
assert("toUpper" in dir(strings))
assert(strings.__name__ == "strings")
assert(strings.__file__ is nil)
print("import_forms ok")
