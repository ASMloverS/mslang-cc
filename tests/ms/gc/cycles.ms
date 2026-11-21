first := []
second := [first]
first.append(second)
assert(first[0][0] == first)
first = nil
second = nil
checksum := 0
for i := 0; i < 20000; i++ {
    temporary := [i + 5000, i + 6000]
    text := "cycle-abcdefghijklmnopqrstuvwxyz0123456789" + "ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210"
    assert(temporary[1] == i + 6000)
    assert(len(text) == 78)
    checksum += 1
}
assert(checksum == 20000)
print("gc cycles ok")
