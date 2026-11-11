func format(
    first,
    second,
    separator = ":",
) {
    return first + separator + second
}

assert(format(second = "b", first = "a") == "a:b")
assert(format("a", separator = "-", second = "b") == "a-b")
print("a", "b", sep = ", ", end = "!\n")
print("keyword args ok")
