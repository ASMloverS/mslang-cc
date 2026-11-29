class A {
    pass
}

class B < A {
    func value(self) {
        return super.missing()
    }
}

B().value()
