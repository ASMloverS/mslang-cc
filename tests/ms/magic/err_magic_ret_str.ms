class BadText {
    func __str__(self) {
        return 1
    }
}

str(BadText())
