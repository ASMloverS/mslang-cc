class A {
    func __init__(self, value) {
        self.number = value
    }

    func value(self) {
        return self.number
    }

    func origin(self) {
        return "A"
    }
}

class B < A {
    func __init__(self, value) {
        super.__init__(value + 1)
    }

    func value(self) {
        return super.value() * 2
    }

    func origin(self) {
        return "B" + super.origin()
    }
}

class C < B {
    pass
}

class D < C {
    func value(self) {
        return super.value() + 1
    }
}

item := D(4)
assert(item.number == 5)
assert(item.value() == 11)
assert(item.origin() == "BA")
print("super calls ok")
