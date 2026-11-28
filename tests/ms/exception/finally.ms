func normalPaths() {
    trace := []
    try {
        trace.append("try-normal")
    } finally {
        trace.append("finally-normal")
    }
    try {
        raise ValueError("handled")
    } except ValueError {
        trace.append("except-handled")
    } finally {
        trace.append("finally-handled")
    }
    try {
        try {
            raise ValueError("unmatched")
        } except TypeError {
            trace.append("wrong-except")
        } finally {
            trace.append("finally-unmatched")
        }
    } except ValueError {
        trace.append("outer-catch")
    }
    return trace
}

assert(normalPaths() == [
    "try-normal",
    "finally-normal",
    "except-handled",
    "finally-handled",
    "finally-unmatched",
    "outer-catch",
])

func returnPath(trace) {
    try {
        trace.append("try-return")
        return trace
    } finally {
        trace.append("finally-return")
    }
}

returnTrace := []
assert(returnPath(returnTrace) == ["try-return", "finally-return"])
assert(returnTrace == ["try-return", "finally-return"])

func multiReturn(trace) {
    try {
        return "left", "right"
    } finally {
        trace.append("finally-multi")
    }
}

multiTrace := []
first, second := multiReturn(multiTrace)
assert(first == "left")
assert(second == "right")
assert(multiTrace == ["finally-multi"])

func tailValue() {
    return "tail"
}

func tailPath(trace) {
    try {
        return tailValue()
    } finally {
        trace.append("finally-tail")
    }
}

tailTrace := []
assert(tailPath(tailTrace) == "tail")
assert(tailTrace == ["finally-tail"])

func loopPaths() {
    trace := []
    for i := 0; i < 3; i++ {
        try {
            if i == 0 {
                continue
            }
            if i == 2 {
                break
            }
            trace.append("body-1")
        } finally {
            trace.append(i)
        }
    }
    return trace
}

assert(loopPaths() == [0, "body-1", 1, 2])

func nestedReturn(trace) {
    try {
        try {
            return trace
        } finally {
            trace.append("inner-return")
        }
    } finally {
        trace.append("outer-return")
    }
}

nestedTrace := []
assert(nestedReturn(nestedTrace) == ["inner-return", "outer-return"])

func fallthroughAfterReturn(shouldReturn) {
    try {
        if shouldReturn {
            return "returned"
        }
    } finally {
        pass
    }
}

assert(fallthroughAfterReturn(true) == "returned")
assert(fallthroughAfterReturn(false) is nil)

func overrideReturn() {
    try {
        return "try"
    } finally {
        return "finally"
    }
}

assert(overrideReturn() == "finally")

func swallowException() {
    try {
        raise ValueError("discarded")
    } finally {
        return "swallowed"
    }
}

assert(swallowException() == "swallowed")

func overrideException() {
    try {
        try {
            raise ValueError("original")
        } finally {
            raise RuntimeError("replacement")
        }
    } except RuntimeError as e {
        return e.message
    }
}

assert(overrideException() == "replacement")

handlerTrace := []
try {
    try {
        raise ValueError("handler original")
    } except ValueError {
        handlerTrace.append("except-raise")
        raise TypeError("handler replacement")
    } finally {
        handlerTrace.append("finally-handler")
    }
} except TypeError {
    handlerTrace.append("outer-handler")
}
assert(handlerTrace == ["except-raise", "finally-handler", "outer-handler"])

nestedExceptionTrace := []
try {
    try {
        try {
            raise ValueError("nested")
        } finally {
            nestedExceptionTrace.append("inner-exception")
        }
    } finally {
        nestedExceptionTrace.append("outer-exception")
    }
} except ValueError {
    nestedExceptionTrace.append("caught")
}
assert(nestedExceptionTrace == ["inner-exception", "outer-exception", "caught"])
print("ok: finally")
