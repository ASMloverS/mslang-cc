func outer() {
    value := 42
    func inner() {
        value += 1
        return value
    }
    assert(inner() == 43)
    assert(value == 43)
    value = 50
    assert(inner() == 51)
    assert(value == 51)
}

outer()
print("write capture ok")
