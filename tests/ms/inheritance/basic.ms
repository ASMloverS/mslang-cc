func chooseBase() {
    return Animal
}

class Animal {
    func __init__(self, name) {
        self.name = name
    }

    func speak(self) {
        return "animal:" + self.name
    }

    func describe(self) {
        return self.speak()
    }
}

class Dog < Animal {
    func speak(self) {
        return "dog:" + self.name
    }
}

class Puppy < Dog {
    pass
}

class Adopted < chooseBase() {
    pass
}

puppy := Puppy("P")
assert(puppy.name == "P")
assert(puppy.speak() == "dog:P")
assert(puppy.describe() == "dog:P")
puppy.speak = "shadow"
assert(puppy.speak == "shadow")
assert(puppy.describe() == "dog:P")
adopted := Adopted("A")
assert(adopted.speak() == "animal:A")
print("inheritance basic ok")
