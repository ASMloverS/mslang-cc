maxValue := 9223372036854775807
minValue := -9223372036854775808

assert(maxValue + 1 == 9223372036854775808)
assert(maxValue + 2 == 9223372036854775809)
assert(minValue - 1 == -9223372036854775809)
assert(minValue - 2 == -9223372036854775810)
assert(minValue * -1 == 9223372036854775808)
assert(minValue div -1 == 9223372036854775808)
assert(9223372036854775808 - 1 == maxValue)
assert(-9223372036854775809 + 1 == minValue)

demoted := (2 ** 70) - (2 ** 70 - 5)
assert(demoted == 5)
total := 0
for i in range(demoted) {
    total += i
}
assert(total == 10)
assert(-256 - 1 == -257)
assert(4095 + 1 == 4096)
print("ok: bigint word boundaries")
