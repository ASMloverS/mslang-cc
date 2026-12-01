breakEvents := []
for value in [1, 2, 3] {
    try {
        if value == 2 {
            break
        }
        breakEvents.append(value)
    } finally {
        breakEvents.append(value + 10)
    }
}
assert(breakEvents == [1, 11, 12])
continueEvents := []
for value in [1, 2, 3] {
    try {
        if value == 2 {
            continue
        }
        continueEvents.append(value)
    } finally {
        continueEvents.append(value + 10)
    }
}
assert(continueEvents == [1, 11, 12, 3, 13])
closures := []
for value in [1, 2, 3] {
    try {
        closures.append(lambda: value)
        continue
    } finally {
        closures.append(lambda: value + 10)
    }
}
assert(closures[0]() == 1)
assert(closures[1]() == 11)
assert(closures[2]() == 2)
assert(closures[3]() == 12)
assert(closures[4]() == 3)
assert(closures[5]() == 13)
print("for finally ok")
