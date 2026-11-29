import "fmt"

class Both {
    func __str__(self) {
        return "str"
    }

    func __repr__(self) {
        return "repr"
    }
}

class ReprOnly {
    func __repr__(self) {
        return "repr-only"
    }
}

class WideText {
    func __str__(self) {
        return "中文x"
    }
}

class Default {
    pass
}

both := Both()
reprOnly := ReprOnly()
wideText := WideText()
plain := Default()
assert(fmt.sprintf("%v", both) == "str")
assert(str(both) == "str")
assert(str([both]) == "[repr]")
assert(str(reprOnly) == "repr-only")
assert(fmt.sprintf("%v", reprOnly) == "repr-only")
assert(str(plain) == "<Default instance>")
assert(fmt.sprintf("%v", plain) == "<Default instance>")
assert(fmt.sprintf("%.2v", wideText) == "中文")
assert(fmt.sprintf("[%5v]", wideText) == "[  中文x]")
assert(fmt.sprintf("%v", 1.5) == str(1.5))
assert(fmt.sprintf("%f", 42) == "42.000000")
assert(fmt.sprintf("%d %d", true, false) == "1 0")
assert(fmt.sprintf("%f %f", true, false) == "1.000000 0.000000")
print("matrix ok")
