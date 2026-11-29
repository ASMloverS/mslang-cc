class Adder {
    func __init__(self, number) {
        self.number = number
    }

    func __call__(self, delta) {
        return self.number + delta
    }
}

class Child < Adder {
    pass
}

class Plain {
    pass
}

adder := Child(4)
assert(adder(5) == 9)
assert(callable(adder))
assert(callable(Adder))
assert(callable(len))
assert(not callable(Plain()))
print("magic call ok")
