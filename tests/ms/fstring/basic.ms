func increment(value) {
    return value + 1
}

assert(f"" == "")
assert(f"plain" == "plain")
value := 41
assert(f"{value}" == "41")
assert(f"{value + 1}" == "42")
assert(f"value = {value}!" == "value = 41!")
assert(f"{value}|{value + 1}" == "41|42")
assert(f"{value}" == str(value))
assert(f"{1.5}" == str(1.5))
assert(f"{true}" == str(true))
assert(f"{nil}" == str(nil))
assert(f"{"text"}" == str("text"))
assert(f"{[1, 2]}" == str([1, 2]))
assert(f"{ {"a": 1}}" == str({"a": 1}))
items := [0, 1, 2, 3]
assert(f"{increment(2)}|{items[1:3]}" == "3|[1, 2]")
assert(f"{"yes" if value > 0 else "no"}" == "yes")
assert(f"{(lambda: 9)()}" == "9")
print("basic ok")
