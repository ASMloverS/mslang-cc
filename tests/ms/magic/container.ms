class Box {
    func __init__(self) {
        self.values = {}
    }

    func __len__(self) {
        return len(self.values)
    }

    func __getitem__(self, key) {
        return self.values[key]
    }

    func __setitem__(self, key, value) {
        self.values[key] = value
    }

    func __delitem__(self, key) {
        del self.values[key]
    }

    func __contains__(self, key) {
        return key in self.values
    }

    func __iter__(self) {
        return "iter"
    }

    func __next__(self) {
        return "next"
    }

    func __enter__(self) {
        return "enter"
    }

    func __exit__(self) {
        return "exit"
    }
}

box := Box()
assert(len(box) == 0)
box["answer"] = 42
assert(box["answer"] == 42)
assert("answer" in box)
assert(not ("missing" in box))
assert(len(box) == 1)
del box["answer"]
assert(not ("answer" in box))
assert(box.__iter__() == "iter")
assert(box.__next__() == "next")
assert(box.__enter__() == "enter")
assert(box.__exit__() == "exit")
print("magic container ok")
