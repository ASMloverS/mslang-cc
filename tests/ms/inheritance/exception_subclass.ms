class MyError < Exception {
    pass
}

class ChildError < MyError {
    pass
}

class CustomError < Exception {
    func __init__(self, message, code) {
        self.message = message
        self.code = code
    }

    func __str__(self) {
        return "custom:" + self.message
    }
}

class RaisedError < Exception {
    func __init__(self, message = "raised") {
        self.message = message
    }
}

class MyExit < SystemExit {
    pass
}

empty := MyError()
assert(empty.message is nil)
assert(str(empty) == "MyError")
error := ChildError("boom")
assert(error.message == "boom")
assert(str(error) == "ChildError: boom")
assert(isinstance(error, MyError))
assert(isinstance(error, Exception))
try {
    raise ChildError("caught")
} except Exception as e {
    assert(e.message == "caught")
}
try {
    raise ChildError("exact")
} except MyError as e {
    assert(e.message == "exact")
}
try {
    raise ChildError("not value")
} except ValueError {
    assert(false)
} except MyError as e {
    assert(e.message == "not value")
}
custom := CustomError("bad", 7)
assert(custom.code == 7)
assert(str(custom) == "custom:bad")
try {
    raise custom
} except CustomError as e {
    assert(e.code == 7)
    assert(str(e) == "custom:bad")
}
try {
    raise RaisedError
} except RaisedError as e {
    assert(e.message == "raised")
}
try {
    raise MyExit(7)
} except SystemExit as e {
    assert(e.message == 7)
}
print("exception subclass ok")
