func none() {
    return
}

func one() {
    return 7
}

func pair() {
    return 3, 4
}

func conditional(value) {
    if value {
        return value, value + 1
    }
    return 0
}

assert(none() is nil)
assert(one() == 7)
first, second := pair()
assert(first == 3)
assert(second == 4)
third, fourth := conditional(10)
assert(third == 10)
assert(fourth == 11)
assert(conditional(false) == 0)
print("multi return ok")
