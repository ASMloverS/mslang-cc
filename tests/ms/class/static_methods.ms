// Static methods never receive an implicit receiver.
class Animal {
    func __init__(self, name) {
        self.name = name
    }

    func same(self) {
        return "instance"
    }

    func speak(self, punctuation) {
        return self.name + punctuation
    }

    static func same() {
        return "static"
    }

    static func create(name) {
        return Animal(name)
    }

    static func describe(prefix, name) {
        return prefix + name
    }

    static func selfFirst(self) {
        return self
    }
}

animal := Animal.create("cat")
assert(animal.name == "cat")
assert(Animal.same() == "static")
assert(animal.same() == "instance")
assert(Animal.speak(animal, "!") == "cat!")
assert(animal.create("dog").name == "dog")
assert(Animal.describe(prefix = "a", name = "b") == "ab")
assert(animal.describe("c", "d") == "cd")
assert(Animal.selfFirst(42) == 42)
assert(animal.selfFirst(43) == 43)
print("static methods ok")
