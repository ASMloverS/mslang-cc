class BadInt {
    func __int__(self) {
        return "7"
    }
}

int(BadInt())
