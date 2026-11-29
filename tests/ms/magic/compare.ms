class Key {
    func __init__(self, value) {
        self.value = value
    }

    func __eq__(self, other) {
        return self.value == other.value
    }

    func __hash__(self) {
        return self.value
    }

    func __lt__(self, other) {
        return self.value < other.value
    }

    func __le__(self, other) {
        return self.value <= other.value
    }

    func __gt__(self, other) {
        return self.value > other.value
    }

    func __ge__(self, other) {
        return self.value >= other.value
    }
}

class RightKey {
    func __eq__(self, other) {
        return true
    }
}

class Plain {
    pass
}

class NotEqual {
    func __eq__(self, other) {
        return true
    }

    func __ne__(self, other) {
        return false
    }
}

values := {Key(3): "three"}
assert(values[Key(3)] == "three")
assert(Key(3) == Key(3))
assert(Key(3) != Key(4))
assert(Plain() == RightKey())
assert(NotEqual() == NotEqual())
assert(not (NotEqual() != NotEqual()))
assert(Key(1) < Key(2))
assert(Key(1) <= Key(1))
assert(Key(2) > Key(1))
assert(Key(2) >= Key(2))
assert(Key(1) < Key(2) < Key(3))
assert(hash(Key(3)) == hash(Key(3)))
assert([Key(3)] == [Key(3)])
assert(Key(3) in [Key(3)])
print("magic compare ok")
