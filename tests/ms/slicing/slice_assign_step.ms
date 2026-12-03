xs := [0, 1, 2, 3, 4]
xs[::2] = [9, 8, 7]
assert(xs == [9, 1, 8, 3, 7])
xs[::-1] = [1, 2, 3, 4, 5]
assert(xs == [5, 4, 3, 2, 1])
xs[4:1:-2] = [9, 8]
assert(xs == [5, 4, 8, 2, 9])
xs[2:2:-1] = []
assert(xs == [5, 4, 8, 2, 9])
try {
    xs[::2] = [1, 2]
    assert(false)
} except ValueError {
    pass
}
try {
    xs[::2] = [1, 2, 3, 4]
    assert(false)
} except ValueError {
    pass
}
assert(xs == [5, 4, 8, 2, 9])
del xs[::2]
assert(xs == [4, 2])
xs = [0, 1, 2, 3, 4]
del xs[4:1:-2]
assert(xs == [0, 1, 3])
del xs[::-1]
assert(xs == [])
print("slice assign step ok")
