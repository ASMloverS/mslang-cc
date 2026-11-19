values := [1, "two", 3.0, [4, 5]]
assert(1 in values)
assert(2 not in values)
assert("two" in values)
assert("missing" not in values)
assert(3.0 in values)
assert([4, 5] in values)
assert([4, 6] not in values)
print("membership ok")
