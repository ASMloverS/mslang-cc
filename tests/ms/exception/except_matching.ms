firstMatch := ""
try {
    raise ValueError("ordered")
} except Exception {
    firstMatch = "Exception"
} except ValueError {
    firstMatch = "ValueError"
}
assert(firstMatch == "Exception")

secondMatch := ""
try {
    raise ValueError("ordered")
} except ValueError {
    secondMatch = "ValueError"
} except Exception {
    secondMatch = "Exception"
}
assert(secondMatch == "ValueError")

func catches(errorType, value) {
    try {
        raise value
    } except errorType {
        return true
    }
    return false
}

assert(catches(ArithmeticError, ZeroDivisionError("zero")))
assert(catches(LookupError, IndexError("index")))
assert(catches(LookupError, KeyError("key")))
assert(catches(OSError, FileNotFoundError("missing")))
assert(catches(ValueError, UnicodeError("unicode")))
assert(catches(RuntimeError, RecursionError("deep")))
negativePropagated := false
try {
    catches(ValueError, TypeError("type"))
} except TypeError {
    negativePropagated = true
}
assert(negativePropagated)

multiTypeCount := 0
try {
    raise TypeError("type")
} except (TypeError, KeyError) {
    multiTypeCount += 1
}
try {
    raise KeyError("key")
} except (TypeError, KeyError) {
    multiTypeCount += 1
}
assert(multiTypeCount == 2)

bareCaught := false
try {
    raise RuntimeError("ordinary")
} except {
    bareCaught = true
}
assert(bareCaught)

try {
    try {
        raise SystemExit
    } except {
        assert(false, "bare except caught SystemExit")
    }
} except SystemExit {
    pass
}

try {
    try {
        raise KeyboardInterrupt
    } except {
        assert(false, "bare except caught KeyboardInterrupt")
    }
} except KeyboardInterrupt {
    pass
}
print("ok: except_matching")
