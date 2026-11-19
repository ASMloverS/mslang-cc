empty := []
assert(not empty)
assert(len(empty) == 0)
items := [1, "two", 3.0]
assert(items)
assert(len(items) == 3)
assert(items[0] == 1)
assert(items[1] == "two")
assert(items[-3] == 1)
assert(items[-1] > 2.9 and items[-1] < 3.1)
items[0] = 4
items[-1] = 6
assert(items[0] == 4)
assert(items[-1] == 6)
items[0] += 3
assert(items[0] == 7)
del items[-2]
assert(len(items) == 2)
assert(items[0] == 7)
assert(items[-1] == 6)
targetCalls := 0
indexCalls := 0
func getItems() {
    global targetCalls
    targetCalls += 1
    return items
}
func getIndex() {
    global indexCalls
    indexCalls += 1
    return 0
}
getItems()[getIndex()] += 1
assert(targetCalls == 1)
assert(indexCalls == 1)
assert(items[0] == 8)
print("list basic ok")
