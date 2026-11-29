func allocate() {
    index := 0
    while index < 20000 {
        text := "this is a deliberately long temporary string that is not interned " + str(index)
        index += 1
    }
}

func make() {
    result := {}
    result[Key(1)] = 1
    return result
}

class Key {
    func __init__(self, number) {
        self.number = number
    }

    func __hash__(self) {
        allocate()
        return self.number
    }

    func __eq__(self, other) {
        return self.number == other.number
    }
}

values := {Key(1): "value"}
assert(values[Key(1)] == "value")
assert(make() == make())
assert(Key(1) in make())
print("magic gc protocols ok")
