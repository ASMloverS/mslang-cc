import "fmt"

class Writer {
    func write(self, text) {
        return text
    }
}

writer := Writer()
fmt.fprintf(writer, "%d", 1)
