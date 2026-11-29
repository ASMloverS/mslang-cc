class A {
    func value(self) {
        func nested() {
            return super.value()
        }
        return nested()
    }
}
