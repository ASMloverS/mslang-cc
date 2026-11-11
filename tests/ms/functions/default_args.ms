// Mutable module state verifies that default expressions run at definition time.
DEFAULT_EVALUATIONS := 0

func nextDefault() {
    global DEFAULT_EVALUATIONS
    DEFAULT_EVALUATIONS += 1
    return DEFAULT_EVALUATIONS
}

func greet(name, greeting = "hello") {
    return greeting + ", " + name
}

func trailingDefaults(first, second = 2, third = 3) {
    return first * 100 + second * 10 + third
}

func outerDefault() {
    value := 7
    func inner(result = value + 1) {
        return result
    }
    return inner()
}

func counted(value = nextDefault()) {
    return value
}

func shared(items = []) {
    return items
}

assert(DEFAULT_EVALUATIONS == 1)
assert(greet("Bob") == "hello, Bob")
assert(greet("Bob", "hi") == "hi, Bob")
assert(greet("Bob", greeting = "welcome") == "welcome, Bob")
assert(trailingDefaults(1) == 123)
assert(trailingDefaults(1, 4) == 143)
assert(trailingDefaults(1, 4, 5) == 145)
assert(outerDefault() == 8)
assert(counted() == 1)
assert(counted() == 1)
assert(counted(9) == 9)
assert(DEFAULT_EVALUATIONS == 1)
assert(shared() is shared())
print("default args ok")
