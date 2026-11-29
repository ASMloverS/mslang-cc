class BadCompare {
    func __eq__(self, other) {
        return 1
    }
}

BadCompare() == BadCompare()
