values := {}

class Key {
    func __init__(self, number) {
        self.number = number
        self.calls = 0
    }

    func __hash__(self) {
        return self.number
    }

    func __eq__(self, other) {
        self.calls += 1
        if self.calls == 1 {
            return false
        }
        index := 0
        while index < 20 {
            values[str(index)] = index
            index += 1
        }
        return true
    }
}

key := Key(1)
values[key] = "old"
values[Key(1)] = "new"
assert(len(values) == 21)
assert(values[key] == "new")
print("dict mutation ok")
