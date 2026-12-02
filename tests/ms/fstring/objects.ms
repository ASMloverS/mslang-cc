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

both := Both()
reprOnly := ReprOnly()
wideText := WideText()
assert(f"{both}" == "str")
assert(f"{reprOnly}" == "repr-only")
assert(f"{wideText:.2s}" == "中文")
assert(f"{wideText:>5}" == "  中文x")
print("objects ok")
