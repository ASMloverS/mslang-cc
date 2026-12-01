class Countdown {
    func __init__(self, n) { self.n = n }
    func __iter__(self) { return self }
    func __next__(self) {
        if self.n == 0 {
            raise StopIteration("done")
        }
        self.n = self.n - 1
        return self.n
    }
}
seen := []
for value in Countdown(3) {
    seen.append(value)
}
assert(seen == [2, 1, 0])
class Separate {
    func __iter__(self) { return Countdown(2) }
}
iterator := iter(Separate())
assert(next(iterator) == 1)
assert(next(iterator, 9) == 0)
assert(next(iterator, 9) == 9)
class Invalid {
    func __iter__(self) { return 42 }
}
invalid := false
try {
    iter(Invalid())
} except TypeError {
    invalid = true
}
assert(invalid)
class NotIterator {
    func __iter__(self) { return self }
}
notIterator := false
try {
    iter(NotIterator())
} except TypeError {
    notIterator = true
}
assert(notIterator)
print("custom iterator ok")
