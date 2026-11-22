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
print("matrix ok")
