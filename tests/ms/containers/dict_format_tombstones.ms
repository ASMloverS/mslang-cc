firstRemoved := {"a": 1, "b": 2}
del firstRemoved["a"]
print(firstRemoved)
print(str(firstRemoved))

middleRemoved := {"a": 1, "b": 2, "c": 3}
del middleRemoved["b"]
print(middleRemoved)
print(str(middleRemoved))

allRemoved := {"a": 1, "b": 2}
del allRemoved["a"]
del allRemoved["b"]
print(allRemoved)
print(str(allRemoved))
