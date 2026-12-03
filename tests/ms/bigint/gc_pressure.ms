values := []
for i in range(300) {
    value := 2 ** 100 + i
    values.append(value)
    assert(2 ** 300 + i == 2 ** 300 + i)
}

for i in range(300) {
    assert(values[i] == 2 ** 100 + i)
    assert(str(values[i]) == str(2 ** 100 + i))
}

mapping := {}
for i in range(100) {
    mapping[2 ** 200 + i] = i
}
for i in range(100) {
    assert(mapping[2 ** 200 + i] == i)
}
print("ok: bigint gc pressure")
