func shadowLocal() {
    x := 7
    values := [x + 1 for x in [1, 2]]
    assert(x == 7)
    return values
}

x := 100
assert([x * 2 for x in [1, 2]] == [2, 4])
assert(x == 100)
assert([x for x in [1] for x in [2]] == [2])
assert(shadowLocal() == [2, 3])
seen := []
for value in [1, 2, 3] {
    mapped := [value * 2 for value in [value]]
    seen.append(mapped[0])
    if value == 1 {
        continue
    }
    if value == 2 {
        break
    }
}
assert(seen == [2, 4])
print("scope ok")
