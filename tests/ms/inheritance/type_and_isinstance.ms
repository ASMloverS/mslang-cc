class Animal {
    pass
}

class Dog < Animal {
    pass
}

class Puppy < Dog {
    pass
}

animal := Animal()
dog := Dog()
puppy := Puppy()
assert(type(puppy) == Puppy)
assert(isinstance(puppy, Animal))
assert(isinstance(puppy, Dog))
assert(isinstance(puppy, Puppy))
assert(not isinstance(animal, Dog))
assert(not isinstance(dog, Puppy))
assert(issubclass(Puppy, Animal))
assert(issubclass(Puppy, Dog))
assert(issubclass(Puppy, Puppy))
assert(not issubclass(Animal, Puppy))
assert(puppy is puppy)
assert(not (puppy is dog))
assert(puppy == puppy)
assert(puppy != dog)
print("type inheritance ok")
