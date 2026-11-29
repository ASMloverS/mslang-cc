class BadBool {
    func __bool__(self) {
        return 1
    }
}

bool(BadBool())
