source := {"a": 1, "b": 2}
doubled := [key: value * 2 for key, value in source]
assert(doubled == {"a": 2, "b": 4})
assert(doubled.keys() == ["a", "b"])
braced := {key: value + 1 for key, value in source}
assert(braced == {"a": 2, "b": 3})
assert({key: source[key] for key in source.keys()} == source)
duplicates := {key % 2: key for key in [1, 2, 3]}
assert(duplicates == {1: 3, 0: 2})
assert(duplicates.keys() == [1, 0])
print("dict basic ok")
