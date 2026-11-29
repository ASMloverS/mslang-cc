import "math"

func isClose(actual, expected) {
    return math.abs(actual - expected) < 1e-12
}

assert(math.sin(0) == 0.0 and math.cos(0) == 1.0)
assert(isClose(math.sin(math.pi / 2), 1.0))
assert(isClose(math.tan(math.pi / 4), 1.0))
assert(isClose(math.asin(1), math.pi / 2))
assert(isClose(math.acos(-1), math.pi))
assert(isClose(math.atan(1), math.pi / 4))
assert(isClose(math.atan2(1, 1), math.pi / 4))
assert(math.atan2(0, 0) == 0.0)
print("trig ok")
