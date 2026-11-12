func outer() {
    value := 1
    func middle() {
        func inner() {
            value += 1
            return value
        }
        return inner
    }
    return middle
}

middle := outer()
inner := middle()
assert(inner() == 2)
assert(inner() == 3)
print("nested chain ok")
