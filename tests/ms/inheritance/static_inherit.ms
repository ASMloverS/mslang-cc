class Animal {
    func identify(self) {
        return "instance"
    }

    static func identify() {
        return "animal static"
    }

    static func kingdom() {
        return "Animalia"
    }
}

class Dog < Animal {
    static func identify() {
        return "dog static"
    }
}

class Puppy < Dog {
    pass
}

assert(Puppy.kingdom() == "Animalia")
assert(Puppy().kingdom() == "Animalia")
assert(Animal.identify() == "animal static")
assert(Animal().identify() == "instance")
assert(Dog.identify() == "dog static")
assert(Dog().identify() == "instance")
assert(Puppy.identify() == "dog static")
print("static inheritance ok")
