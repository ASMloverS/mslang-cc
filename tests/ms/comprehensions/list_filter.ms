numbers := [-2, 0, 1, 2, 3]
threshold := 1
assert([x for x in numbers if x > 0] == [1, 2, 3])
assert([x for x in numbers if x > threshold] == [2, 3])
assert([x for x in numbers if true] == numbers)
assert([x for x in numbers if false] == [])
assert([x for x in numbers if x > 99] == [])
print("list filter ok")
