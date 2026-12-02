class Manager {
    func __init__(self, events) {
        self.events = events
    }

    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        self.events.append(excValue)
        return true
    }
}

func run() {
    events := []
    for i := 0; i < 2000; i++ {
        with Manager(events) {
            if i % 2 == 0 {
                raise ValueError(f"pressure-{i}")
            }
        }
    }
    return events
}

events := run()
assert(len(events) == 2000)
assert(events[0].message == "pressure-0")
assert(events[1] is nil)
assert(events[1998].message == "pressure-1998")
print("ok: gc pressure")
