import "math"

func rejectBigZeroDivision() {
    try {
        value := 2 ** 100
        result := value div 0
        print(result)
    } except ZeroDivisionError {
        return
    }
    assert(false)
}

func rejectBigZeroModulo() {
    try {
        value := 2 ** 100
        result := value % 0
        print(result)
    } except ZeroDivisionError {
        return
    }
    assert(false)
}

func rejectNegativeShift() {
    try {
        result := 2 ** 100 << -1
        print(result)
    } except ValueError {
        return
    }
    assert(false)
}

func rejectBigShiftCount() {
    try {
        result := 2 ** 100 >> 2 ** 63
        print(result)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectHugeExponent() {
    try {
        result := 2 ** (2 ** 63)
        print(result)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectPositiveInfinity() {
    try {
        value := int(math.inf)
        print(value)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectNegativeInfinity() {
    try {
        value := int(-math.inf)
        print(value)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectNan() {
    try {
        value := int(math.nan)
        print(value)
    } except ValueError {
        return
    }
    assert(false)
}

func rejectMalformedString() {
    try {
        value := int("12x")
        print(value)
    } except ValueError {
        return
    }
    assert(false)
}

rejectBigZeroDivision()
rejectBigZeroModulo()
rejectNegativeShift()
rejectBigShiftCount()
rejectHugeExponent()
rejectPositiveInfinity()
rejectNegativeInfinity()
rejectNan()
rejectMalformedString()
print("ok: bigint error semantics")
