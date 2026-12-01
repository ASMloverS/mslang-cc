functions := [(lambda: x) for x in [1, 2, 3]]
assert(functions[0]() == 1)
assert(functions[1]() == 2)
assert(functions[2]() == 3)
filtered := [(lambda: x) for x in [0, 1, 2] if x > 0]
assert(filtered[0]() == 1)
assert(filtered[1]() == 2)
cascaded := [(lambda: x + y) for x in [1, 2] for y in [10, 20]]
assert(cascaded[0]() == 11)
assert(cascaded[1]() == 21)
assert(cascaded[2]() == 12)
assert(cascaded[3]() == 22)
nested := [[(lambda: x) for y in [0]] for x in [1, 2]]
assert(nested[0][0]() == 1)
assert(nested[1][0]() == 2)
print("closure capture ok")
