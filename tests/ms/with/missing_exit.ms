class MissingExit {
    func __enter__(self) {
        return self
    }
}

with MissingExit() {
    pass
}
