func makeLambdaAccessors() {
    value := 5
    func set(nextValue) {
        value = nextValue
        return value
    }
    read := lambda: value
    write := lambda nextValue: set(nextValue)
    return read, write
}

reader, writer := makeLambdaAccessors()
assert(reader() == 5)
assert(writer(9) == 9)
assert(reader() == 9)
print("lambda capture ok")
