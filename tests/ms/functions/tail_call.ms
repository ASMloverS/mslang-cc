func isEven(value) {
    if value == 0 {
        return true
    }
    return isOdd(value - 1)
}

func isOdd(value) {
    if value == 0 {
        return false
    }
    return isEven(value - 1)
}

func target(first, second) {
    return first - second
}

func keywordTail() {
    return target(second = 4, first = 10)
}

func keywordTailAfterCall(target, first, second) {
    target(second = second, first = first)
    return target(second = second, first = first)
}

assert(isEven(100000))
assert(isOdd(99999))
assert(isEven(0))
assert(isOdd(0) == false)
assert(keywordTail() == 6)
assert(keywordTailAfterCall(target, 10, 4) == 6)
print("tail call ok")
