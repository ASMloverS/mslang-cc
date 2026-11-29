class ReprOnly {
    func __repr__(self) {
        return "ReprOnly()"
    }
}

class Text {
    func __str__(self) {
        return "text"
    }

    func __repr__(self) {
        return "Text()"
    }
}

class Child < Text {
    pass
}

text := Child()
assert(str(text) == "text")
assert(repr(text) == "Text()")
text.__str__ = lambda: "shadow"
assert(str(text) == "text")
reprOnly := ReprOnly()
assert(str(reprOnly) == "ReprOnly()")
assert(repr(reprOnly) == "ReprOnly()")
print("magic str repr ok")
