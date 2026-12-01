xs := [1, 2, 3]
seen := []
for x in xs {
    if x == 2 {
        continue
    }
    seen.append(x)
}
assert(seen == [1, 3])
broken := []
for x in xs {
    if x == 2 {
        break
    }
    broken.append(x)
}
assert(broken == [1])
empty := []
for x in empty {
    assert(false)
}
nested := []
for x in [1, 2] {
    for y in [3, 4] {
        nested.append(x * 10 + y)
    }
}
assert(nested == [13, 14, 23, 24])
growing := [1]
appended := []
for x in growing {
    appended.append(x)
    if len(growing) < 3 {
        growing.append(x + 1)
    }
}
assert(appended == [1, 2, 3])
print("for list ok")
