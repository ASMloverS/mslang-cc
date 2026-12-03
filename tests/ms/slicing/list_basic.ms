xs := [0, 1, 2, 3, 4]
assert(xs[1:3] == [1, 2])
assert(xs[1:] == [1, 2, 3, 4])
assert(xs[:3] == [0, 1, 2])
assert(xs[:] == xs)
assert(xs[nil:nil:nil] == xs)
assert(xs[2:2] == [])
assert(xs[99:] == [])
assert(xs[-99:99] == xs)
assert(xs[-99:-98] == [])
assert(xs[-3:-1] == [2, 3])
assert(xs[3:1] == [])
empty := []
assert(empty[:] == [])
assert(empty[:] is not empty)
copy := xs[:]
assert(copy is not xs)
copy[0] = 99
assert(xs[0] == 0)
nested := [[1, 2]]
nestedCopy := nested[:]
assert(nestedCopy is not nested)
assert(nestedCopy[0] is nested[0])
print("list basic ok")
