class WideText {
    func __str__(self) {
        return "中文x"
    }
}

wideText := WideText()
longText := "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghij"
width := 8
for i := 0; i < 2000; i++ {
    formatted := f"{longText}|{i:{width}d}|{wideText:>5}"
    assert(len(formatted) > len(longText))
}
assert(f"{wideText}" == "中文x")
print("gc_pressure ok")
