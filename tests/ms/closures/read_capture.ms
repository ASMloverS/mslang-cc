func makeReader() {
    value := 10
    func read() {
        return value
    }
    assert(read() == 10)
    value = 20
    assert(read() == 20)
    return read
}

reader := makeReader()
assert(reader() == 20)
print("read capture ok")
