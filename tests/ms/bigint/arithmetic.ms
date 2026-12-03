assert(str(2 ** 100) == "1267650600228229401496703205376")
assert(str(2 ** 64) == "18446744073709551616")
assert(str((-2) ** 101) == "-2535301200456458802993406410752")
assert((2 ** 70 + 3) * (2 ** 65 - 7) == 43556142965880123315158488870686709252075)

factorial := 1
for i in range(1, 51) {
    factorial *= i
}
assert(str(factorial) == "30414093201713378043612608166064768844377641568960512000000000000")

assert(2 ** 70 + 2 ** 70 == 2 ** 71)
assert(2 ** 70 - 2 ** 71 == -(2 ** 70))
assert(-(2 ** 70) * 3 == -(3 * 2 ** 70))
assert((-7) div 2 == -4)
assert(7 div (-2) == -4)
assert((-7) div (-2) == 3)
assert(7 % 3 == 1)
assert((-7) % 3 == 2)
assert(7 % (-3) == -2)
assert((-7) % (-3) == -1)
assert((-(2 ** 100) - 7) div 3 == -((2 ** 100 + 7) div 3) - 1)

dividends := [2 ** 100 + 12345, -(2 ** 100) - 12345, 2 ** 130 + 2 ** 70 + 9]
divisors := [2 ** 63 + 25, -(2 ** 63 + 25), 97, -97]
for dividend in dividends {
    for divisor in divisors {
        quotient := dividend div divisor
        remainder := dividend % divisor
        assert(dividend == quotient * divisor + remainder)
        if divisor > 0 {
            assert(0 <= remainder and remainder < divisor)
        } else {
            assert(divisor < remainder and remainder <= 0)
        }
    }
}

assert((2 ** 70) / 2 == 2.0 ** 69)
assert(0 ** 0 == 1)
assert(2 ** -3 == 0.125)
print("ok: bigint arithmetic")
