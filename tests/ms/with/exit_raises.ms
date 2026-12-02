class ReplacingExit {
    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        raise RuntimeError("replacement")
    }
}

func returnReplacement() {
    try {
        with ReplacingExit() {
            return "return value"
        }
    } except RuntimeError as e {
        return e.message
    }
}

assert(returnReplacement() == "replacement")

original := ValueError("original")
try {
    with ReplacingExit() {
        raise original
    }
} except RuntimeError as e {
    assert(e.message == "replacement")
    assert(e.__context__ is original)
}

try {
    with ReplacingExit() {
        pass
    }
} except RuntimeError as e {
    assert(e.message == "replacement")
}

class BadArity {
    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue) {
        return false
    }
}

try {
    with BadArity() {
        pass
    }
    assert(false)
} except TypeError {
    pass
}

class BadArityZero {
    func __enter__(self) {
        return self
    }

    func __exit__(self) {
        return false
    }
}

try {
    with BadArityZero() {
        pass
    }
    assert(false)
} except TypeError {
    pass
}

class NonCallableEnter {
    func __init__(self) {
        self.__enter__ = 1
    }

    func __exit__(self, excType, excValue, traceback) {
        return false
    }
}

try {
    with NonCallableEnter() {
        pass
    }
    assert(false)
} except TypeError {
    pass
}

class NonCallableExit {
    func __init__(self) {
        self.__exit__ = 1
    }

    func __enter__(self) {
        return self
    }
}

try {
    with NonCallableExit() {
        pass
    }
    assert(false)
} except TypeError {
    pass
}
print("ok: exit raises")
