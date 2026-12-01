mapping := {"a": 1, "b": 2}
assert([key for key, value in mapping] == ["a", "b"])
assert([value for key, value in mapping] == [1, 2])
assert([index + value for index, value in enumerate([10, 20])] == [10, 21])
assert([first + second for first, second in [[1, 2], [3, 4]]] == [3, 7])
print("unpack ok")
