class BadContains {
    func __contains__(self, item) {
        return 1
    }
}

1 in BadContains()
