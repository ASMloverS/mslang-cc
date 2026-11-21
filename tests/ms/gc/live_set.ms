survivors := []
for i := 0; i < 10000; i++ {
    survivors.append(i + 5000)
    garbage := [i, i + 1, i + 2, i + 3]
    text := "live-set-abcdefghijklmnopqrstuvwxyz" + "0123456789-ABCDEFGHIJKLMNOPQRSTUVWXYZ"
    assert(garbage[3] == i + 3)
    assert(len(text) == 72)
}
assert(len(survivors) == 10000)
for i := 0; i < len(survivors); i++ {
    assert(survivors[i] == i + 5000)
}
print("gc live set ok")
