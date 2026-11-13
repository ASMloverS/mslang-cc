// Initialization forwards arguments and creates independent attribute storage.
class Point {
    func __init__(self, x, y) {
        self.x = x
        self.y = y
    }
}

class Empty {
    pass
}

first := Point(1, 2)
second := Point(10, 20)
assert(first.x == 1)
assert(first.y == 2)
assert(second.x == 10)
assert(second.y == 20)
first.x = 99
assert(second.x == 10)
empty := Empty()
assert(str(first) == "<Point instance>")
assert(str(empty) == "<Empty instance>")
print("instantiate ok")
