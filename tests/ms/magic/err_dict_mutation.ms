values := {}

class Key {
    func __init__(self) {
        self.calls = 0
    }

    func __hash__(self) {
        return 1
    }

    func __eq__(self, other) {
        self.calls += 1
        values[str(self.calls)] = self.calls
        return false
    }
}

key := Key()
values[key] = "first"
values[Key()] = "second"
