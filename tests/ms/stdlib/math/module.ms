import "math"

assert(math.__name__ == "math")
assert(math.__doc__ == "mathematical functions and constants")
names := [
    "floor", "ceil", "trunc", "abs", "sqrt", "pow", "exp", "log", "log2", "log10",
    "sin", "cos", "tan", "asin", "acos", "atan", "atan2", "isNaN", "isInf", "isFinite",
    "gcd", "lcm", "factorial",
]
for i := 0; i < len(names); i++ {
    assert(hasattr(math, names[i]))
}
print("module ok")
