// Class values bind globally and construct empty instances.
class Empty {
    pass
}

class A {
    func first(self) {
        pass
    }

    func second(self) {
        pass
    }
}

func identity(value) {
    return value
}

Alias := A
empty := Empty()
assert(Alias is A)
assert(identity(A) is A)
assert(str(empty) == "<Empty instance>")
print(A)
print("class basic ok")
