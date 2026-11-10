func apply(function, value) {
    return function(value)
}

identity := lambda: 42
double := lambda value: value * 2
choose := lambda value: value + 1 if value > 0 else value - 1
assert(identity() == 42)
assert(double(21) == 42)
assert(apply(lambda value: value + 5, 37) == 42)
assert(choose(1) == 2)
assert(choose(-1) == -2)
print("lambda ok")
