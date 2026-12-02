import "strings"

caught := 0
try {
    print(f"{"a":d}")
} except ValueError as error {
    assert(strings.contains(error.message, "integer format"))
    caught += 1
}
spec := "x"
try {
    print(f"{1:{spec}d}")
} except ValueError as error {
    assert(strings.contains(error.message, "format specification"))
    caught += 1
}
assert(caught == 2)
print("errors_caught ok")
