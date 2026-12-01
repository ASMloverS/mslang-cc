pairs := []
for index, value in enumerate(["a", "b"]) {
    pairs.append([index, value])
}
assert(pairs == [[0, "a"], [1, "b"]])
shifted := enumerate([7, 8], 5)
assert(next(shifted) == [5, 7])
assert(next(shifted) == [6, 8])
assert(next(shifted, nil) is nil)
keywordStart := enumerate([3], start = 4)
assert(next(keywordStart) == [4, 3])
combined := []
for left, right in zip([1, 2, 3], "xy") {
    combined.append([left, right])
}
assert(combined == [[1, "x"], [2, "y"]])
triple := next(zip([1], [2], [3]))
assert(triple == [1, 2, 3])
empty := zip()
assert(next(empty, "done") == "done")
print("enumerate zip ok")
