import "fmt"

class Writer {
    func __init__(self) {
        self.text = ""
        self.calls = 0
    }

    func write(self, text) {
        self.text += text
        self.calls += 1
        return len(text)
    }
}

writer := Writer()
assert(fmt.fprintf(writer, "%d-%s", 1, "a") == 3)
assert(writer.text == "1-a")
assert(writer.calls == 1)
print("fprintf ok")
