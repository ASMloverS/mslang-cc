checksum := 0
for i := 0; i < 20000; i++ {
    values := [i, i + 1, i + 2]
    garbage := "abcdefghijklmnopqrstuvwxyz0123456789" + "ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210"
    assert(len(garbage) == 72)
    checksum = (checksum + values[0] + values[2]) % 1000000007
}
assert(checksum == 400020000)
print("gc alloc pressure ok")
