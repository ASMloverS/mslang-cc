func failWithLiveClosure() {
    value := 42
    func read() {
        return value
    }
    result := nil + 1
}

failWithLiveClosure()
