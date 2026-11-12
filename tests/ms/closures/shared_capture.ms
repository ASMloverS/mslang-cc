func makeAccessors() {
    value := 0
    func get() {
        return value
    }
    func set(nextValue) {
        value = nextValue
    }
    return get, set
}

getter, setter := makeAccessors()
assert(getter() == 0)
setter(7)
assert(getter() == 7)
setter(11)
assert(getter() == 11)
print("shared capture ok")
