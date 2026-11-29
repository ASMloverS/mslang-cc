import "math"

assert(math.pi > 3.14159265 and math.pi < 3.14159266)
assert(math.e > 2.71828182 and math.e < 2.71828183)
assert(math.isInf(math.inf) and math.inf > 1e308)
assert(math.inf == math.inf)
assert(math.nan != math.nan and math.isNaN(math.nan))
print("constants ok")
