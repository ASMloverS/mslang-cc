func square(value) {
    return value * value
}

numbers := [1, 2, 3]
assert([x for x in []] == [])
assert([x for x in [7]] == [7])
assert([x * x for x in numbers] == [1, 4, 9])
assert([square(x) for x in numbers] == [1, 4, 9])
assert([x if x > 1 else 0 for x in numbers] == [0, 2, 3])
assert([[10, 20][x] for x in [0, 1]] == [10, 20])
assert([x for x in "ab"] == ["a", "b"])
print("list basic ok")
