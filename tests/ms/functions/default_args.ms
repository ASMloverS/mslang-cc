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
assert(counted() == 1)
assert(counted() == 1)
assert(counted(9) == 9)
assert(DEFAULT_EVALUATIONS == 1)
assert(shared() is shared())
print("default args ok")
