import "fmt"

values := [0, 1.5, true, nil, "text", [1, "x"], {"a": 1}]
for i := 0; i < len(values); i++ {
    value := values[i]
    assert(fmt.sprintf("%v", value) == str(value))
}
assert(fmt.sprintf("%s", "text") == "text")
assert(fmt.sprintf("%s %% %v", "text", 7) == "text % 7")
assert(fmt.sprintf("%d %d %d", -42, 0, 42) == "-42 0 42")
assert(fmt.sprintf("%x %o %b", 255, 8, 5) == "ff 10 101")
assert(fmt.sprintf("%x", -255) == "-ff")
assert(fmt.sprintf("%f", 1.5) == "1.500000")
assert(fmt.sprintf("%.2f", 3.14159) == "3.14")
assert(fmt.sprintf("%f %d %f", 2, true, false) == "2.000000 1 0.000000")
minInt := -9223372036854775807 - 1
assert(fmt.sprintf("%d", minInt) == "-9223372036854775808")
assert(fmt.sprintf("%x", minInt) == "-8000000000000000")
assert(fmt.sprintf("%b", minInt) == "-1000000000000000000000000000000000000000000000000000000000000000")
longFloat := fmt.sprintf("%.100f", 1.5)
assert(len(longFloat) == 102)
assert(fmt.sprintf("%t %t", true, false) == "true false")
assert(fmt.sprintf("%q", "a\n\"\\") == "\"a\\n\\\"\\\\\"")
assert(fmt.sprintf("%q", "\t\r\x08") == "\"\\t\\r\\x08\"")
assert(fmt.sprintf("%q", "\x01\x1f\x7f") == "\"\\x01\\x1f\\x7f\"")
assert(fmt.sprintf("%q", "中") == "\"中\"")
pointer := fmt.sprintf("%p", values)
assert(fmt.sprintf("%.2s", pointer) == "0x")
assert(pointer == fmt.sprintf("%p", values))
assert(fmt.sprintf("[%8.3t]", true) == fmt.sprintf("[%8.3s]", "true"))
assert(fmt.sprintf("[%-8.3q]", "中") == fmt.sprintf("[%-8.3s]", "\"中\""))
assert(fmt.sprintf("[%24p]", values) == fmt.sprintf("[%24s]", pointer))
print("sprintf verbs ok")
