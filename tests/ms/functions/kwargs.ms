func collect(**options) {
    return options
}

func combined(first, second = 2, *rest, **options) {
    assert(first == 1)
    assert(second == 2)
    assert(len(rest) == 2)
    assert(str(rest) == "[3, 4]")
    return options
}

empty := collect()
assert(len(empty) == 0)
options := collect(alpha = 1, beta = 2)
assert(len(options) == 2)
assert(str(options) == "{\"alpha\": 1, \"beta\": 2}")
combinedOptions := combined(1, 2, 3, 4, enabled = true)
assert(len(combinedOptions) == 1)
assert(str(combinedOptions) == "{\"enabled\": true}")
print("kwargs ok")
