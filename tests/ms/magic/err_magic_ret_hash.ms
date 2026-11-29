class BadHash {
    func __hash__(self) {
        return "bad"
    }
}

hash(BadHash())
