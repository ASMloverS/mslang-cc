// Mutable module state verifies global access from a called function.
COUNTER := 40

// incrementCounter adds two to the module-level counter.
func incrementCounter() {
    global COUNTER
    COUNTER += 2
}

incrementCounter()
assert(COUNTER == 42)
print("c api globals ok")
