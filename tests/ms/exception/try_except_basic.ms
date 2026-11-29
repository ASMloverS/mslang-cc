caught := ""
try {
    raise ValueError("bad")
} except ValueError as e {
    assert(e.message == "bad")
    assert(str(e) == "ValueError: bad")
    e.message = "changed"
    assert(e.message == "changed")
    caught = "yes"
}
assert(caught == "yes")

empty := ValueError()
assert(str(empty) == "ValueError")
empty.message = nil
assert(str(empty) == "ValueError")

exceptRan := false
finallyRan := false
try {
    pass
} except ValueError {
    exceptRan = true
} finally {
    finallyRan = true
}
assert(not exceptRan)
assert(finallyRan)
print("ok: try_except_basic")
