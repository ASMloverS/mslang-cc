func outer() {
    value := 42
    func inner() {
        return value
    }
    return inner()
}

outer()
