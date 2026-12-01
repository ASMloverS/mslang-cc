listIterator := iter([10, 20])
dictIterator := iter({"a": 1})
stringIterator := iter("界x")
rangeIterator := iter(range(2))
assert(iter(listIterator) == listIterator)
assert(iter(dictIterator) == dictIterator)
assert(iter(stringIterator) == stringIterator)
assert(iter(rangeIterator) == rangeIterator)
numbers := iter([10, 20])
assert(next(numbers) == 10)
assert(numbers.__next__() == 20)
assert(next(numbers, 99) == 99)
assert(next(numbers, 98) == 98)
exhausted := false
try {
    next(numbers)
} except StopIteration {
    exhausted = true
}
assert(exhausted)
pair := next(iter({"k": 7}))
assert(pair == ["k", 7])
assert(next(iter("界")) == "界")
assert(next(iter(range(4, 6))) == 4)
badIterable := false
try {
    iter(42)
} except TypeError {
    badIterable = true
}
assert(badIterable)
badIterator := false
try {
    next(42)
} except TypeError {
    badIterator = true
}
assert(badIterator)
print("iter next ok")
