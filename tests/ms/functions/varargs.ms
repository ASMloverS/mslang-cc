func collect(*items) {
    return items
}

func mixed(first, *rest) {
    assert(first == 1)
    return rest
}

empty := collect()
assert(len(empty) == 0)
single := collect(10)
assert(len(single) == 1)
assert(str(single) == "[10]")
multiple := collect(10, 20, 30)
assert(len(multiple) == 3)
assert(str(multiple) == "[10, 20, 30]")
rest := mixed(1, 2, 3)
assert(len(rest) == 2)
assert(str(rest) == "[2, 3]")
assert(len(mixed(1)) == 0)
print("varargs ok")
