messageCaught := false
try {
    raise ValueError("m")
} except ValueError as e {
    assert(e.message == "m")
    messageCaught = true
}
assert(messageCaught)

classCaught := false
try {
    raise ValueError
} except ValueError as e {
    assert(e.message is nil)
    classCaught = true
}
assert(classCaught)

saved := ValueError("saved")
savedTraceback := nil
try {
    raise saved
} except ValueError as e {
    savedTraceback = e.traceback
}
try {
    raise saved
} except ValueError as e {
    assert(e == saved)
    assert(e.traceback == savedTraceback)
}

invalidCount := 0
try {
    raise 42
} except TypeError {
    invalidCount += 1
}
try {
    raise "bad"
} except TypeError {
    invalidCount += 1
}
try {
    raise ValueError("x") from "bad"
} except TypeError {
    invalidCount += 1
}
try {
    ValueError("a", "b")
} except TypeError {
    invalidCount += 1
}
assert(invalidCount == 4)

cause := ValueError("class cause")
classFromCaught := false
try {
    raise ValueError from cause
} except ValueError as e {
    assert(e.__cause__ == cause)
    classFromCaught = true
}
assert(classFromCaught)

try {
    raise 42 from cause
} except TypeError as e {
    assert(e.traceback != nil)
    invalidCount += 1
}
try {
    ValueError("a", "b")
} except TypeError as e {
    assert(e.traceback != nil)
    invalidCount += 1
}
try {
    raise ValueError("value") from ValueError
} except TypeError as e {
    assert(e.traceback != nil)
    invalidCount += 1
}
assert(invalidCount == 7)
print("ok: raise_forms")
