// Construction ignores initializer returns and allows nested initialization.
class Inner {
    func __init__(self, value) {
        self.value = value
    }
}

class Outer {
    func __init__(self, value) {
        self.inner = Inner(value)
        self.setMessage("ready")
        return 42
    }

    func setMessage(self, message) {
        self.message = message
    }
}

outer := Outer(7)
assert(outer.inner.value == 7)
assert(outer.message == "ready")
assert(str(outer) == "<Outer instance>")
print("init protocol ok")
