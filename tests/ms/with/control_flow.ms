class Manager {
    func __init__(self, events, name) {
        self.events = events
        self.name = name
    }

    func __enter__(self) {
        self.events.append(f"enter:{self.name}")
        return 42
    }

    func __exit__(self, excType, excValue, traceback) {
        assert(excType is nil and excValue is nil and traceback is nil)
        self.events.append(f"exit:{self.name}")
        return true
    }
}

func returnValue() {
    return "returned"
}

func returnPath(events) {
    with Manager(events, "return") as value {
        assert(value == 42)
        return returnValue()
    }
}

func multiReturnPath(events) {
    with Manager(events, "multi") {
        return "left", "right"
    }
}

func loopPaths(events) {
    for i := 0; i < 4; i++ {
        with Manager(events, f"loop-{i}") {
            if i == 0 {
                continue
            }
            if i == 2 {
                break
            }
            events.append(f"body-{i}")
        }
    }
}

func mixedFinally(events) {
    try {
        with Manager(events, "mixed") {
            return "mixed-result"
        }
    } finally {
        events.append("finally")
    }
}

events := []
assert(returnPath(events) == "returned")
assert(events == ["enter:return", "exit:return"])

events = []
first, second := multiReturnPath(events)
assert(first == "left" and second == "right")
assert(events == ["enter:multi", "exit:multi"])

events = []
loopPaths(events)
assert(events == [
    "enter:loop-0", "exit:loop-0",
    "enter:loop-1", "body-1", "exit:loop-1",
    "enter:loop-2", "exit:loop-2",
])

events = []
assert(mixedFinally(events) == "mixed-result")
assert(events == ["enter:mixed", "exit:mixed", "finally"])
print("ok: control flow")
