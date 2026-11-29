class BadLength {
    func __len__(self) {
        return "1"
    }
}

len(BadLength())
