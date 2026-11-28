func inner() {
    raise ValueError("trace")
}

func outer() {
    return 1 + inner()
}

try {
    outer()
} except ValueError as e {
    frames := e.traceback
    assert(len(frames) == 3)
    assert(frames[0]["function"] == "inner")
    assert(frames[0]["line"] == 2)
    assert(frames[0]["file"] != "")
    assert(frames[1]["file"] == frames[0]["file"])
    assert(frames[1]["function"] == "outer")
    assert(frames[1]["line"] == 6)
    assert(frames[2]["function"] == "<module>")
    assert(frames[2]["line"] == 10)

    pressure := []
    for i := 0; i < 2000; i++ {
        pressure.append("allocated traceback pressure")
    }
    assert(len(pressure) == 2000)
    assert(e.traceback == frames)
}
print("ok: traceback")
