class Recorder {
    func __init__(self, events, name, result = false) {
        self.events = events
        self.name = name
        self.result = result
    }

    func __enter__(self) {
        self.events.append(f"enter:{self.name}")
        return self.name
    }

    func __exit__(self, excType, excValue, traceback) {
        self.events.append(["exit", self.name, excType, excValue, traceback])
        return self.result
    }
}

func makeRecorder(events) {
    events.append("make")
    return Recorder(events, "outer", true)
}

events := []
with makeRecorder(events) as value {
    events.append(f"body:{value}")
}
assert(value == "outer")
assert(events[0] == "make")
assert(events[1] == "enter:outer")
assert(events[2] == "body:outer")
assert(events[3][0] == "exit" and events[3][1] == "outer")
assert(events[3][2] is nil and events[3][3] is nil and events[3][4] is nil)
assert(len(events) == 4)

with Recorder(events, "plain") {
    events.append("plain-body")
}
assert(events[5] == "plain-body")
assert(events[6][2] is nil and events[6][3] is nil and events[6][4] is nil)

class InheritedRecorder < Recorder {
    pass
}

events = []
with InheritedRecorder(events, "inherited") {
    pass
}
assert(len(events) == 2)
assert(events[0] == "enter:inherited")
assert(events[1][0] == "exit" and events[1][1] == "inherited")
print("ok: basic")
