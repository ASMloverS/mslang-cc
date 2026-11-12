func identity(value) {
    return value
}

func makeEscaped() {
    value := 42
    func read() {
        return value
    }
    return read
}

func makeTailEscaped() {
    value := 77
    func read() {
        return value
    }
    return identity(read)
}

escaped := makeEscaped()
tailEscaped := makeTailEscaped()
assert(escaped() == 42)
assert(tailEscaped() == 77)
print("escape ok")
