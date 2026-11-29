import "strings"

empty := strings.builder()
assert(empty.toString() == "")
builder := strings.builder()
returned := builder.write("a")
assert(returned is builder)
assert(builder.write("中").toString() == "a中")
assert(builder.toString() == "a中")
assert(str(builder) == "a中")
assert(isinstance(builder, type(builder)))
assert(str(type(builder)) == "<type 'StringBuilder'>")
assert(builder.write("!").toString() == "a中!")
assert(strings.builder().write("a").write("b").toString() == "ab")
assert(type(strings.builder())().toString() == "")
large := strings.builder()
for i := 0; i < 2000; i++ {
    assert(large.write("ab") is large)
}
assert(large.toString() == strings.repeat("ab", 2000))
print("builder ok")
