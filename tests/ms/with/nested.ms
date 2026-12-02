class Manager {
    func __init__(self, events, name, suppress = false) {
        self.events = events
        self.name = name
        self.suppress = suppress
    }

    func __enter__(self) {
        self.events.append(f"enter:{self.name}")
        return self.name
    }

    func __exit__(self, excType, excValue, traceback) {
        if excValue is nil {
            self.events.append(f"exit:{self.name}")
        } else {
            self.events.append(f"exit-exc:{self.name}")
        }
        return self.suppress
    }
}

events := []
with Manager(events, "outer") as outerValue {
    with Manager(events, f"{outerValue}-inner") {
        events.append("body")
    }
}
assert(events == ["enter:outer", "enter:outer-inner", "body", "exit:outer-inner", "exit:outer"])

events = []
with Manager(events, "a") {
    with Manager(events, "b") {
        with Manager(events, "c") {
            pass
        }
    }
}
assert(events == ["enter:a", "enter:b", "enter:c", "exit:c", "exit:b", "exit:a"])

events = []
with Manager(events, "outer") {
    with Manager(events, "inner", true) {
        raise ValueError("inner suppressed")
    }
}
assert(events == ["enter:outer", "enter:inner", "exit-exc:inner", "exit:outer"])

events = []
with Manager(events, "outer", true) {
    with Manager(events, "inner") {
        raise ValueError("outer suppressed")
    }
}
assert(events == ["enter:outer", "enter:inner", "exit-exc:inner", "exit-exc:outer"])

class ReplacingInner {
    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        raise RuntimeError("inner replacement")
    }
}

class CheckingOuter {
    func __init__(self, original) {
        self.original = original
    }

    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        assert(excType is RuntimeError)
        assert(excValue.message == "inner replacement")
        assert(excValue.__context__ is self.original)
        return true
    }
}

original := ValueError("nested original")
with CheckingOuter(original) {
    with ReplacingInner() {
        raise original
    }
}
print("ok: nested")
