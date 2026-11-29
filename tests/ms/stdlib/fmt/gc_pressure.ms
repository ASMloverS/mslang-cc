import "fmt"

class Writer {
    func __init__(self) {
        self.calls = 0
        self.lastText = ""
    }

    func write(self, text) {
        self.calls += 1
        self.lastText = text
        return len(text)
    }
}

longText := "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789abcdefghij"
writer := Writer()
for i := 0; i < 2000; i++ {
    formatted := fmt.sprintf("%s|%q|%08d|%.2f", longText, "line\n\"\\中", i, 1.25)
    assert(len(formatted) > len(longText))
    written := fmt.fprintf(writer, "%s:%d", longText, i)
    assert(written == len(longText) + 1 + len(str(i)))
}
assert(writer.calls == 2000)
assert(writer.lastText == fmt.sprintf("%s:%d", longText, 1999))
assert(fmt.__name__ == "fmt")
assert(fmt.sprintf("%d-%s", 7, "alive") == "7-alive")
assert(fmt.fprintf(writer, "%s", "ok") == 2)
assert(writer.lastText == "ok")
print("gc pressure ok")
