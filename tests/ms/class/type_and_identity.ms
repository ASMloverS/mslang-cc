// Class identity and instance type checks use object identity.
class Point {
    func __init__(self, value) {
        self.value = value
    }
}

class Other {
    pass
}

first := Point(1)
second := Point(1)
assert(type(first) == Point)
assert(type(Point) == type(Other))
assert(type(Point) == type(type(1)))
assert(isinstance(first, Point))
assert(not isinstance(first, Other))
assert(first is first)
assert(first is not second)
assert(first == first)
assert(first != second)
assert(first)
if first {
    assert(true)
} else {
    assert(false)
}
print("type and identity ok")
