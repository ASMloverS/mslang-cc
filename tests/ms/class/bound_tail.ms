// Bound-method tail recursion reuses the current VM frame.
class TailCounter {
    func __init__(self) {
        self.count = 0
    }

    func run(self, remaining) {
        self.count += 1
        if remaining == 0 {
            return self.count
        }
        return self.run(remaining - 1)
    }
}

counter := TailCounter()
assert(counter.run(1500) == 1501)
print("bound tail ok")
