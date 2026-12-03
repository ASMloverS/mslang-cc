class Countdown {
    func __init__(self, remaining) {
        self.remaining = remaining
    }

    func __iter__(self) {
        return self
    }

    func __next__(self) {
        if self.remaining == 0 {
            raise StopIteration("done")
        }
        self.remaining = self.remaining - 1
        return self.remaining
    }
}

class BrokenIterator {
    func __init__(self) {
        self.count = 0
    }

    func __iter__(self) {
        return self
    }

    func __next__(self) {
        if self.count > 0 {
            raise ValueError("broken iterator")
        }
        self.count = self.count + 1
        return 99
    }
}

xs := [0, 1, 2, 3, 4]
xs[1:4] = [9]
assert(xs == [0, 9, 4])
xs[1:2] = [8, 9]
assert(xs == [0, 8, 9, 4])
xs[1:3] = [7, 6, 5]
assert(xs == [0, 7, 6, 5, 4])
xs[2:2] = [99]
assert(xs == [0, 7, 99, 6, 5, 4])
xs[:] = xs
assert(xs == [0, 7, 99, 6, 5, 4])
xs[1:3] = range(8, 10)
assert(xs == [0, 8, 9, 6, 5, 4])
xs[1:4] = Countdown(4)
assert(xs == [0, 3, 2, 1, 5, 4])
unchanged := xs[:]
try {
    xs[1:4] = BrokenIterator()
    assert(false)
} except ValueError as e {
    assert(e.message == "broken iterator")
}
assert(xs == unchanged)
del xs[1:4]
assert(xs == [0, 5, 4])
xs[:] = []
assert(xs == [])
xs = [0, 1, 2, 3]
del xs[:]
assert(xs == [])
print("slice assign ok")
