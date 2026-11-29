class Number {
    func __int__(self) {
        return 7
    }

    func __float__(self) {
        return 2.5
    }
}

class Child < Number {
    pass
}

number := Child()
assert(int(number) == 7)
assert(float(number) == 2.5)
print("magic convert ok")
