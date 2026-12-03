values := [0, 1, -1, 7, -7, 2 ** 100, -(2 ** 100)]
for value in values {
    assert(~value == -value - 1)
}

bigValue := 2 ** 100
assert((bigValue + 0xFF) & 0xFF == 0xFF)
assert(-1 & bigValue == bigValue)
assert(bigValue | 0 == bigValue)
assert(bigValue ^ bigValue == 0)
assert((-7) & 3 == 1)
assert((-7) | 3 == -5)
assert((-7) ^ 3 == -6)
assert((-bigValue) & bigValue == bigValue)

assert(1 << 100 == bigValue)
assert((bigValue << 70) >> 70 == bigValue)
assert((-bigValue << 70) >> 70 == -bigValue)
assert((-7) >> 1 == -4)
assert(-bigValue >> 99 == -2)
assert(bigValue >> 1000 == 0)
assert(-bigValue >> 1000 == -1)
assert(1 >> 100 == 0)
assert(-1 >> 100 == -1)
print("ok: bigint bitwise shifts")
