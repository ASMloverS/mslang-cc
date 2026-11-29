import "math"

func isClose(actual, expected) {
    return math.abs(actual - expected) < 1e-12
}

assert(isClose(math.sqrt(2), 1.4142135623730951))
assert(math.pow(2, 10) == 1024.0 and type(math.pow(2, 10)) == type(0.0))
assert(isClose(math.pow(2.0, 0.5), math.sqrt(2)))
assert(math.pow(-8, 2) == 64.0 and math.pow(0, 0) == 1.0)
assert(math.exp(0) == 1.0 and math.isInf(math.exp(1000.0)))
assert(isClose(math.log(math.e), 1.0))
assert(isClose(math.log(8, 2), 3.0))
assert(isClose(math.log2(1024), 10.0))
assert(isClose(math.log10(1000), 3.0))
print("pow log ok")
