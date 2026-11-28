caughtCount := 0
try {
    1 / 0
} except ZeroDivisionError as e {
    assert(e.message != "")
    caughtCount += 1
}
try {
    1 + "x"
} except TypeError as e {
    assert(e.message != "")
    caughtCount += 1
}
try {
    missingRuntimeName
} except NameError as e {
    assert(e.message != "")
    caughtCount += 1
}
try {
    assert(false, "runtime assertion")
} except AssertionError as e {
    assert(e.message != "")
    caughtCount += 1
}

func recurse() {
    return 1 + recurse()
}

try {
    recurse()
} except RecursionError as e {
    assert(e.message != "")
    caughtCount += 1
}
assert(caughtCount == 5)
print("ok: runtime_errors")
