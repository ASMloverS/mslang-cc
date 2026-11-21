ordered := {"a": 1, "b": 2, "c": 3, "d": 4}
ordered["b"] = 20
assert(ordered.keys() == ["a", "b", "c", "d"])
assert(ordered.values() == [1, 20, 3, 4])
assert(ordered.items() == [["a", 1], ["b", 20], ["c", 3], ["d", 4]])

del ordered["b"]
assert(ordered.keys() == ["a", "c", "d"])
ordered["b"] = 200
assert(ordered.keys() == ["a", "c", "d", "b"])
assert(ordered.values() == [1, 3, 4, 200])
assert(ordered.items() == [["a", 1], ["c", 3], ["d", 4], ["b", 200]])

del ordered["c"]
ordered["e"] = 5
ordered["f"] = 6
ordered["g"] = 7
assert(ordered.keys() == ["a", "d", "b", "e", "f", "g"])
assert(ordered.values() == [1, 4, 200, 5, 6, 7])
assert(ordered.items() == [["a", 1], ["d", 4], ["b", 200], ["e", 5], ["f", 6], ["g", 7]])
print("dict order ok")
