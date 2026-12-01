outer := 99
closures := []
for outer in [1, 2, 3] {
    closures.append(lambda: outer)
}
assert(outer == 99)
assert(closures[0]() == 1)
assert(closures[1]() == 2)
assert(closures[2]() == 3)
func capture() {
    functions := []
    for value in [4, 5, 6] {
        functions.append(lambda: value)
    }
    return functions
}
localClosures := capture()
assert(localClosures[0]() == 4)
assert(localClosures[1]() == 5)
assert(localClosures[2]() == 6)
print("for scope ok")
