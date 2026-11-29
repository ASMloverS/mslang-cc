class Number {
    func __init__(self, number) {
        self.number = number
    }

    func __add__(self, other) {
        return Number(self.number + other.number)
    }

    func __sub__(self, other) {
        return Number(self.number - other.number)
    }

    func __mul__(self, other) {
        return Number(self.number * other.number)
    }

    func __truediv__(self, other) {
        return Number(self.number / other.number)
    }

    func __floordiv__(self, other) {
        return Number(self.number div other.number)
    }

    func __mod__(self, other) {
        return Number(self.number % other.number)
    }

    func __pow__(self, other) {
        return Number(self.number ** other.number)
    }

    func __neg__(self) {
        return Number(-self.number)
    }

    func __pos__(self) {
        return Number(+self.number)
    }

    func __and__(self, other) {
        return Number(self.number & other.number)
    }

    func __or__(self, other) {
        return Number(self.number | other.number)
    }

    func __xor__(self, other) {
        return Number(self.number ^ other.number)
    }

    func __invert__(self) {
        return Number(~self.number)
    }

    func __lshift__(self, other) {
        return Number(self.number << other.number)
    }

    func __rshift__(self, other) {
        return Number(self.number >> other.number)
    }
}

class Child < Number {
    pass
}

five := Child(5)
two := Number(2)
assert((five + two).number == 7)
assert((five - two).number == 3)
assert((five * two).number == 10)
assert((five / two).number == 2.5)
assert((five div two).number == 2)
assert((five % two).number == 1)
assert((five ** two).number == 25)
assert(pow(five, two).number == 25)
assert(pow(2, 3) == 8)
assert(pow(2.0, 3) == 8.0)
assert((-five).number == -5)
assert((+five).number == 5)
three := Number(3)
assert((five & three).number == 1)
assert((five | three).number == 7)
assert((five ^ three).number == 6)
assert((~five).number == -6)
assert((five << two).number == 20)
assert((five >> two).number == 1)
combined := Number(5)
combined += two
assert(combined.number == 7)
print("magic arith ok")
