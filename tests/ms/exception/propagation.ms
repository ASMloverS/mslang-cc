trace := []
readers := []

func inner() {
    try {
        raise ValueError("deep")
    } finally {
        trace.append("inner")
    }
}

func middle() {
    try {
        inner()
    } finally {
        trace.append("middle")
    }
}

func outer() {
    try {
        middle()
    } finally {
        trace.append("outer")
    }
}

try {
    outer()
} except ValueError as e {
    assert(e.message == "deep")
    trace.append("caught")
}
assert(trace == ["inner", "middle", "outer", "caught"])

func unwindWithClosure() {
    value := "closed"
    func readValue() {
        return value
    }
    readers.append(readValue)
    try {
        raise ValueError("close upvalue")
    } finally {
        value = "updated"
    }
}

try {
    unwindWithClosure()
} except ValueError {
    pass
}
assert(len(readers) == 1)
assert(readers[0]() == "updated")

handlerReaders := []
func closeBeforeHandler() {
    try {
        value := "first"
        func readHandlerValue() {
            return value
        }
        handlerReaders.append(readHandlerValue)
        raise ValueError("handler")
    } except ValueError as e {
        pass
    }
}

closeBeforeHandler()
assert(len(handlerReaders) == 1)
assert(handlerReaders[0]() == "first")
print("ok: propagation")
