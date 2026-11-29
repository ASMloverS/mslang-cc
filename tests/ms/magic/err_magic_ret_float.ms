class BadFloat {
    func __float__(self) {
        return 2
    }
}

float(BadFloat())
