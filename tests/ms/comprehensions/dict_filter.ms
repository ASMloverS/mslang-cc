source := {"a": 1, "b": 2, "c": 3}
assert({key: value for key, value in source if value > 1} == {"b": 2, "c": 3})
assert({key: value for key, value in source if key == "a" and value == 1} == {"a": 1})
assert({key: value for key, value in source if false} == {})
print("dict filter ok")
