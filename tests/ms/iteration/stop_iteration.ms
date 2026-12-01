explicitCaught := false
try {
    raise StopIteration("explicit")
} except StopIteration {
    explicitCaught = true
}
assert(explicitCaught)
bodyCaught := false
count := 0
try {
    for value in [1, 2, 3] {
        count += 1
        raise StopIteration("body")
    }
} except StopIteration {
    bodyCaught = true
}
assert(bodyCaught)
assert(count == 1)
class Failing {
    func __init__(self, error) { self.error = error }
    func __iter__(self) { return self }
    func __next__(self) { raise self.error }
}
normalEnd := 0
for value in Failing(StopIteration("done")) {
    normalEnd += 1
}
assert(normalEnd == 0)
valueCaught := false
try {
    for value in Failing(ValueError("bad")) {
        assert(false)
    }
} except ValueError as error {
    assert(error.message == "bad")
    valueCaught = true
}
assert(valueCaught)
print("stop iteration ok")
