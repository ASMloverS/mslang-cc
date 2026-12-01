CALLS := 0
func double(value) {
    global CALLS
    CALLS += 1
    return value * 2
}
mapped := map(double, [1, 2, 3])
assert(CALLS == 0)
assert(next(mapped) == 2)
assert(CALLS == 1)
assert(next(mapped) == 4)
assert(CALLS == 2)
collected := []
for value in mapped {
    collected.append(value)
}
assert(collected == [6])
assert(CALLS == 3)
func isEven(value) { return value % 2 == 0 }
filtered := filter(isEven, [1, 2, 3, 4])
assert(next(filtered) == 2)
assert(next(filtered) == 4)
assert(next(filtered, 0) == 0)
truthy := []
for value in filter(nil, [0, 1, false, 2, "", "x"]) {
    truthy.append(value)
}
assert(truthy == [1, 2, "x"])
print("map filter ok")
