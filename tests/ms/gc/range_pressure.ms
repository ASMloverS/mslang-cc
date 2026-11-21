values := range(50000)
assert(len(values) == 50000)
for i := 0; i < len(values); i++ {
    assert(values[i] == i)
}
print("gc range pressure ok")
