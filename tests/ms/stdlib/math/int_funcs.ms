import "math"

assert(math.gcd(12, 18) == 6 and math.gcd(-12, 18) == 6)
assert(math.gcd(0, 5) == 5 and math.gcd(0, 0) == 0)
assert(math.gcd(-9223372036854775808, 2) == 2)
assert(math.lcm(4, 6) == 12 and math.lcm(-4, 6) == 12)
assert(math.lcm(0, 7) == 0 and math.lcm(-9223372036854775808, 0) == 0)
assert(math.factorial(0) == 1 and math.factorial(1) == 1)
assert(math.factorial(20) == 2432902008176640000)
assert(type(math.gcd(2, 4)) == type(0) and type(math.lcm(2, 4)) == type(0))
print("int funcs ok")
