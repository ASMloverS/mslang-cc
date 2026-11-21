values := [1, "two", 3.0, [4, 5]]
assert(1 in values)
assert(2 not in values)
assert("two" in values)
assert("missing" not in values)
assert(3.0 in values)
assert([4, 5] in values)
assert([4, 6] not in values)
nestedValues := [[4, [5, "six"]]]
assert([4, [5, "six"]] in nestedValues)
assert([4, [5, "seven"]] not in nestedValues)

mapping := {nil: 1, true: 2, "three": 3, 4.5: 4}
assert(nil in mapping)
assert(false not in mapping)
assert(1 in mapping)
assert(1.0 in mapping)
assert("three" in mapping)
assert("missing" not in mapping)
assert(4.5 in mapping)
assert(4 not in mapping)
print("membership ok")
