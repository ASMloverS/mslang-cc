import "math"

bigValue := 2 ** 70
assert(bigValue + 0.5 == float(bigValue) + 0.5)
assert(bigValue - 0.5 == float(bigValue) - 0.5)
assert(bigValue * 1.0 == float(bigValue))
assert(bigValue / 2.0 == float(bigValue) / 2.0)
assert(float(bigValue) == 2.0 ** 70)
assert(float(2 ** 2000) == math.inf)
assert(float(-(2 ** 2000)) == -math.inf)
assert((2 ** 2000) * 1.0 == math.inf)
assert((-(2 ** 2000)) * 1.0 == -math.inf)

converted := int(1e300)
assert(str(converted) == "1000000000000000052504760255204420248704468581108159154915854115511802457988908195786371375080447864043704443832883878176942523235360430575644792184786706982848387200926575803737830233794788090059368953234970799945081119038967640880074652742780142494579258788820056842838115669472196386865459400540160")
assert(int(-1e300) == -converted)
assert(int(3.9) == 3)
assert(int(-3.9) == -3)
print("ok: bigint float mixing")
