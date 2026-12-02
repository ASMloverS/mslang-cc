class MissingEnter {
    func __exit__(self, excType, excValue, traceback) {
        return false
    }
}

with MissingEnter() {
    pass
}
