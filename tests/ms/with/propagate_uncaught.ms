class Propagating {
    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        return false
    }
}

with Propagating() {
    raise ValueError("uncaught")
}
