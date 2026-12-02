class Suppressor {
    func __init__(self, seen) {
        self.seen = seen
    }

    func __enter__(self) {
        return self
    }

    func __exit__(self, excType, excValue, traceback) {
        self.seen.append([excType, excValue, traceback])
        return true
    }
}

seen := []
original := ValueError("boom")
with Suppressor(seen) {
    raise original
}
resumed := true
assert(resumed)
assert(len(seen) == 1)
assert(seen[0][0] is type(original))
assert(seen[0][1] is original)
assert(seen[0][1].message == "boom")
frames := seen[0][2]
assert(len(frames) > 0)
assert(frames[0]["file"] != "")
assert(frames[0]["line"] == 19)
assert(frames[0]["function"] == "<module>")
print("ok: exception args")
