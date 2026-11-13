// Instance methods bind once and remain callable as first-class values.
class Counter {
    func __init__(self, start) {
        self.value = start
    }

    func increment(self, amount) {
        doubled := amount * 2
        self.value += doubled
        return self.value
    }

    func get(self) {
        return self.value
    }
}

func invoke(callable, value) {
    return callable(value)
}

func readCounter(counter) {
    return counter.get()
}

func makeLocalClass(offset) {
    class Local {
        func add(self, value) {
            return value + offset
        }
    }
    return Local
}

counter := Counter(5)
assert(counter.increment(3) == 11)
assert(counter.increment(amount = 2) == 15)
assert(readCounter(counter) == 15)
bound := counter.increment
assert(bound(2) == 19)
assert(invoke(bound, 1) == 21)
counter.increment = 99
assert(counter.increment == 99)
assert(bound(1) == 23)
local := makeLocalClass(10)()
assert(local.add(5) == 15)
print("methods ok")
