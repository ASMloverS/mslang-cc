original := ValueError("original")
try {
    try {
        raise original
    } except ValueError {
        raise RuntimeError("wrapped") from original
    }
} except RuntimeError as wrapped {
    assert(wrapped.__cause__ == original)
}

try {
    try {
        raise original
    } except ValueError {
        raise RuntimeError("implicit")
    }
} except RuntimeError as implicit {
    assert(implicit.__context__ == original)
    assert(implicit.__cause__ is nil)
}

writeback := ValueError("writeback")
writeback.__cause__ = original
writeback.__context__ = original
assert(writeback.__cause__ == original)
assert(writeback.__context__ == original)
writeback.__cause__ = nil
writeback.__context__ = nil
assert(writeback.__cause__ is nil)
assert(writeback.__context__ is nil)

invalidCount := 0
try {
    writeback.__cause__ = "bad"
} except TypeError {
    invalidCount += 1
}
try {
    writeback.__context__ = 42
} except TypeError {
    invalidCount += 1
}
assert(invalidCount == 2)

validationContext := ValueError("validation context")
try {
    try {
        raise validationContext
    } except ValueError {
        ValueError("too", "many")
    }
} except TypeError as e {
    assert(e.__context__ == validationContext)
    assert(e.traceback != nil)
}
print("ok: chaining")
