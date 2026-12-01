source := [3, 1, 2]
ordered := sorted(source)
assert(ordered == [1, 2, 3])
assert(source == [3, 1, 2])
assert(sorted(source, reverse = true) == [3, 2, 1])
assert(sorted(source, nil, true) == [3, 2, 1])
func keyOf(pair) { return pair[0] }
single := sorted([[5, "only"]], key = keyOf)
assert(single == [[5, "only"]])
pairs := [[1, "a"], [0, "z"], [1, "b"], [1, "c"]]
stable := sorted(pairs, key = keyOf)
assert(stable == [[0, "z"], [1, "a"], [1, "b"], [1, "c"]])
reverseStable := sorted(pairs, key = keyOf, reverse = true)
assert(reverseStable == [[1, "a"], [1, "b"], [1, "c"], [0, "z"]])
func collect(values) {
    result := []
    for value in values {
        result.append(value)
    }
    return result
}
assert(collect(reversed([1, 2, 3])) == [3, 2, 1])
assert(collect(reversed("a界🙂")) == ["🙂", "界", "a"])
assert(collect(reversed(range(1, 7, 2))) == [5, 3, 1])
bad := false
try {
    reversed({"a": 1})
} except TypeError {
    bad = true
}
assert(bad)
print("sorted reversed ok")
