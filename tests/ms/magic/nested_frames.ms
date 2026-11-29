func inner(number) {
    if number == 0 {
        return true
    }
    value := inner(number - 1)
    return value
}

class Truth {
    func __bool__(self) {
        return inner(1)
    }
}

truth := Truth()

func outer(number) {
    if number == 0 {
        return true
    }
    value := outer(number - 1)
    if truth {
        return value
    }
    return false
}

assert(outer(6))
assert(outer(14))
assert(outer(30))
assert(outer(62))
assert(outer(126))
print("nested frames ok")
