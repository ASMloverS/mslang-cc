items := []
i := 0
while i < 100 {
    assert(items.append(i) is nil)
    i += 1
}
assert(len(items) == 100)
i = 0
while i < 100 {
    assert(items[i] == i)
    i += 1
}

inserted := [2, 3]
assert(inserted.insert(0, 1) is nil)
assert(inserted.insert(-1, 9) is nil)
assert(inserted.insert(-100, 0) is nil)
assert(inserted.insert(100, 4) is nil)
assert(len(inserted) == 6)
assert(inserted[0] == 0)
assert(inserted[1] == 1)
assert(inserted[2] == 2)
assert(inserted[3] == 9)
assert(inserted[4] == 3)
assert(inserted[5] == 4)
assert(inserted.pop() == 4)
assert(len(inserted) == 5)
assert(inserted[-1] == 3)

removable := ["x", "y", "x", "y"]
assert(removable.remove("x") is nil)
assert(len(removable) == 3)
assert(removable[0] == "y")
assert(removable[1] == "x")
assert(removable[2] == "y")
del removable[-1]
assert(len(removable) == 2)
assert(removable[-1] == "x")

nested := [[1, 2], [3]]
nested[0].append(4)
nested[1].insert(0, 2)
assert(nested[0] == [1, 2, 4])
assert(nested[1] == [2, 3])
nested[0].remove(2)
assert(nested[0] == [1, 4])
assert(nested[1].pop() == 3)
assert(nested[1] == [2])

bound := items.append
assert(bound(100) is nil)
assert(len(items) == 101)
assert(items[100] == 100)
assert(hasattr(items, "append"))
assert(hasattr(items, "insert"))
assert(hasattr(items, "pop"))
assert(hasattr(items, "remove"))
assert(not hasattr(items, "missing"))
extracted := getattr(items, "append")
assert(extracted(101) is nil)
assert(len(items) == 102)
assert(items[-1] == 101)
print("list methods ok")
