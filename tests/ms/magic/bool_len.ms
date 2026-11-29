class FalseValue {
    func __bool__(self) {
        return false
    }

    func __len__(self) {
        return 1
    }
}

class Empty {
    func __len__(self) {
        return 0
    }
}

class NonEmpty {
    func __len__(self) {
        return 2
    }
}

class Plain {
    pass
}

falseValue := FalseValue()
empty := Empty()
nonEmpty := NonEmpty()
plain := Plain()
assert(not falseValue)
assert(not bool(falseValue))
assert(not empty)
assert(bool(nonEmpty))
assert(bool(plain))
assert(not (falseValue or empty))
assert(nonEmpty and plain)
if empty {
    assert(false)
} else {
    assert(true)
}
count := 0
while falseValue {
    count += 1
}
assert(count == 0)
caught := false
try {
    assert(falseValue)
} except AssertionError {
    caught = true
}
assert(caught)
print("", end = "", flush = falseValue)
print("magic bool len ok")
