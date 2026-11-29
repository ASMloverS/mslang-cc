import "math"

assert(not math.isNaN(1) and not math.isInf(1) and math.isFinite(1))
assert(not math.isNaN(1.5) and not math.isInf(1.5) and math.isFinite(1.5))
assert(not math.isNaN(math.inf) and math.isInf(math.inf) and not math.isFinite(math.inf))
assert(math.isInf(-math.inf) and not math.isFinite(-math.inf))
assert(math.isNaN(math.nan) and not math.isInf(math.nan) and not math.isFinite(math.nan))
print("predicates ok")
