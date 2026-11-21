empty := {}
assert(len(empty) == 0)
assert(not empty)

mixed := {nil: "nil", true: "bool", 2: "int", 2.5: "float", "key": "string"}
assert(len(mixed) == 5)
assert(mixed[nil] == "nil")
assert(mixed[true] == "bool")
assert(mixed[2] == "int")
assert(mixed[2.5] == "float")
assert(mixed["key"] == "string")
assert(mixed)

numbers := {1: "int"}
numbers[1.0] = "float"
assert(numbers[1] == "float")
assert(len(numbers) == 1)
numbers[true] = "bool"
assert(numbers[1] == "bool")
assert(numbers[1.0] == "bool")
assert(len(numbers) == 1)
numbers[false] = "false"
numbers[0] = "int zero"
numbers[0.0] = "float zero"
assert(numbers[false] == "float zero")
assert(len(numbers) == 2)

mixed["key"] = "replaced"
assert(mixed["key"] == "replaced")
assert(len(mixed) == 5)
del mixed["key"]
assert(len(mixed) == 4)
assert("key" not in mixed)
print("dict basic ok")
