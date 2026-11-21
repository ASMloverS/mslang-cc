values := {"a": 1, "nil": nil}
assert(values.get("a") == 1)
assert(values.get("missing") is nil)
assert(values.get("nil", 99) is nil)
assert(values.get("missing", 42) == 42)
assert(values.get("missing", nil) is nil)

popped := {"a": 1, "b": 2}
assert(popped.pop("a") == 1)
assert(len(popped) == 1)
assert("a" not in popped)
assert(popped.pop("missing", 42) == 42)
assert(len(popped) == 1)

source := {"a": 1, "b": 2}
keys := source.keys()
snapshotValues := source.values()
items := source.items()
assert(keys == ["a", "b"])
assert(snapshotValues == [1, 2])
assert(items == [["a", 1], ["b", 2]])
assert(len(items[0]) == 2)
assert(items[0][0] == "a")
assert(items[0][1] == 1)
keys.append("c")
snapshotValues[0] = 99
items[0][0] = "changed"
items[0][1] = 100
assert(len(source) == 2)
assert(source["a"] == 1)
assert(source["b"] == 2)
assert("changed" not in source)
assert(source.keys() == ["a", "b"])
assert(source.values() == [1, 2])
assert(source.items() == [["a", 1], ["b", 2]])

updated := {"a": 1}
assert(updated.update({"b": 2, "a": 3}) is nil)
assert(len(updated) == 2)
assert(updated["a"] == 3)
assert(updated["b"] == 2)
assert(updated.keys() == ["a", "b"])
assert(updated.update(updated) is nil)
assert(updated.keys() == ["a", "b"])
assert(updated.values() == [3, 2])

boundGet := updated.get
assert(boundGet("a") == 3)
boundKeys := getattr(updated, "keys")
assert(boundKeys() == ["a", "b"])
assert(hasattr(updated, "get"))
assert(hasattr(updated, "pop"))
assert(hasattr(updated, "keys"))
assert(hasattr(updated, "values"))
assert(hasattr(updated, "items"))
assert(hasattr(updated, "update"))
assert(not hasattr(updated, "missing"))
print("dict methods ok")
