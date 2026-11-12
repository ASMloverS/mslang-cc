VALUE := 1

func shadowLocal() {
    value := 10
    func inner() {
        value := 20
        return value
    }
    assert(inner() == 20)
    assert(value == 10)
}

func captureInsteadOfGlobal() {
    value := 10
    func inner() {
        value += 1
        return value
    }
    assert(inner() == 11)
    assert(VALUE == 1)
}

func writeGlobal() {
    value := 10
    func inner() {
        global VALUE
        VALUE = 99
    }
    inner()
    assert(value == 10)
}

shadowLocal()
captureInsteadOfGlobal()
writeGlobal()
assert(VALUE == 99)
print("shadowing ok")
