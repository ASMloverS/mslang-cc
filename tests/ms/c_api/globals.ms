// Test-only mutable global; single-threaded access is concurrency-safe.
COUNTER := 40

// incrementCounter adds two to the module-level counter.
func incrementCounter() {
    global COUNTER
    COUNTER += 2
}

incrementCounter()
assert(COUNTER == 42)
print("c api globals ok")
