class MissingExit {
    func __init__(self, events) {
        self.events = events
    }

    func __enter__(self) {
        self.events.append("enter")
        return self
    }
}

events := []
try {
    with MissingExit(events) {
        pass
    }
    assert(false)
} except AttributeError {
    pass
}
assert(events == [])
print("ok: protocol order")
