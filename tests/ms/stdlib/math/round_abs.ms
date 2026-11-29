import "math"

assert(math.floor(7) == 7 and type(math.floor(7)) == type(0))
assert(math.ceil(-7) == -7 and type(math.ceil(-7)) == type(0))
assert(math.trunc(0) == 0 and type(math.trunc(0)) == type(0))
assert(math.floor(-2.5) == -3.0 and type(math.floor(-2.5)) == type(0.0))
assert(math.floor(3.7) == 3.0)
assert(math.ceil(-2.5) == -2.0 and math.ceil(2.1) == 3.0)
assert(math.trunc(-2.9) == -2.0 and math.trunc(2.9) == 2.0)
assert(math.abs(-3) == 3 and type(math.abs(-3)) == type(0))
assert(math.abs(3) == 3 and math.abs(0) == 0)
assert(math.abs(-2.5) == 2.5 and type(math.abs(-2.5)) == type(0.0))
assert(math.abs(0.0) == 0.0)
print("round abs ok")
