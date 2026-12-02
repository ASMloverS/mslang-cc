class Manager {
    func __init__(self, result) {
        self.result = result
    }

    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        return self.result
    }
}

class Truthy {
    func __bool__(self) {
        return true
    }
}

class Falsey {
    func __bool__(self) {
        return false
    }
}

func suppresses(result) {
    with Manager(result) {
        raise ValueError("suppressed")
    }
    return true
}

func propagates(result) {
    original := ValueError("propagated")
    try {
        with Manager(result) {
            raise original
        }
    } except ValueError as e {
        assert(e is original)
        return true
    }
    return false
}

for result in [true, 1, "yes", [0], Truthy()] {
    assert(suppresses(result))
}
for result in [false, nil, 0, "", [], Falsey()] {
    assert(propagates(result))
}
print("ok: suppress")
