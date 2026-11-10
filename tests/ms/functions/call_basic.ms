func add(first, second) {
    return first + second
}

func noReturn() {
    pass
}

func apply(function, value) {
    return function(value)
}

func double(value) {
    return value * 2
}

func returnFunction() {
    return double
}

func factorial(value) {
    if value <= 1 {
        return 1
    }
    return value * factorial(value - 1)
}

assert(add(1, 2) == 3)
assert(noReturn() is nil)
alias := add
assert(alias(3, 4) == 7)
assert(apply(double, 21) == 42)
assert(add(double(3), 4) == 10)
assert(returnFunction()(5) == 10)
assert(factorial(6) == 720)
print("call basic ok")
