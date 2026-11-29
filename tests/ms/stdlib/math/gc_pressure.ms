import "math"

func isClose(actual, expected) {
    return math.abs(actual - expected) < 1e-12
}

sink := 0.0
for i := 0; i < 2000; i++ {
    sink += math.sqrt(i)
    sink += math.pow(2, 3)
    sink += math.sin(i)
    assert(math.gcd(12, 18) == 6)
    assert(math.lcm(4, 6) == 12)
    assert(math.factorial(10) == 3628800)
}
assert(math.isFinite(sink))
assert(isClose(math.sqrt(2), 1.4142135623730951))
assert(math.isNaN(math.nan) and math.isInf(math.inf))
print("gc pressure ok")
