func makeCounter() {
    count := 0
    func increment() {
        count += 1
        return count
    }
    return increment
}

firstCounter := makeCounter()
secondCounter := makeCounter()
assert(firstCounter() == 1)
assert(firstCounter() == 2)
assert(secondCounter() == 1)
assert(firstCounter() == 3)
assert(secondCounter() == 2)
print("counter ok")
