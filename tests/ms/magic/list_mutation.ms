values := []
other := [1]

class Key {
    func __eq__(self, value) {
        if len(values) > 0 {
            values.pop()
        }
        if len(other) > 0 {
            other.pop()
        }
        return true
    }
}

values = [Key()]
values.remove(Key())
assert(len(values) == 0)
left := [Key()]
assert(not (left == other))
print("list mutation ok")
