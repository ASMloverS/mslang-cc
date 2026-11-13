// Dynamic attributes support growth, replacement, deletion, and builtins.
class Person {
    func speak(self) {
        return "method"
    }
}

person := Person()
person.name = "Ada"
person.age = 36
person.city = "London"
person.country = "UK"
person.active = true
person.score = 10
person.level = 2
person.note = "first"
person.extra = "growth"
person.age = 37
person.score += 5
assert(person.score == 15)
assert(person.name == "Ada")
assert(person.age == 37)
assert(hasattr(person, "name"))
assert(not hasattr(person, "missing"))
assert(getattr(person, "name") == "Ada")
assert(getattr(person, "missing", 42) == 42)
assert(getattr(Person, "missing", 7) == 7)
setattr(person, "name", "Grace")
assert(person.name == "Grace")
person.speak = "shadow"
assert(person.speak == "shadow")
del person.note
assert(not hasattr(person, "note"))
delattr(person, "extra")
assert(not hasattr(person, "extra"))
assert(person.score == 15)
print("attributes ok")
