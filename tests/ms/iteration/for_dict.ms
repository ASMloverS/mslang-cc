values := {"a": 1, "b": 2, "c": 3}
keys := []
items := []
for key, value in values {
    keys.append(key)
    items.append(value)
}
assert(keys == ["a", "b", "c"])
assert(items == [1, 2, 3])
pairs := []
for pair in values {
    pairs.append(pair)
}
assert(pairs == [["a", 1], ["b", 2], ["c", 3]])
empty := {}
for pair in empty {
    assert(false)
}
print("for dict ok")
