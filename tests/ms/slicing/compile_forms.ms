func makeValues() {
    return [0, 1, 2, 3, 4]
}

func record(events, name, value) {
    events.append(name)
    return value
}

func rightSide(events) {
    return record(events, "rhs", [9, 8])
}

func sliceTarget(events) {
    return record(events, "target", [0, 1, 2, 3])
}

func sliceStart(events) {
    return record(events, "start", 0)
}

func sliceStop(events) {
    return record(events, "stop", 4)
}

func sliceStep(events) {
    return record(events, "step", 2)
}

m := {"k": [0, 1, 2, 3]}
assert(m["k"][1:3] == [1, 2])
assert(makeValues()[::2] == [0, 2, 4])
events := []
selected := sliceTarget(events)[sliceStart(events):sliceStop(events):sliceStep(events)]
assert(selected == [0, 2])
assert(events == ["target", "start", "stop", "step"])
events = []
sliceTarget(events)[sliceStart(events):sliceStop(events):sliceStep(events)] = rightSide(events)
assert(events == ["rhs", "target", "start", "stop", "step"])
events = []
del sliceTarget(events)[sliceStart(events):sliceStop(events):sliceStep(events)]
assert(events == ["target", "start", "stop", "step"])
print("compile forms ok")
