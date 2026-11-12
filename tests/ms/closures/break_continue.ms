// Test-only module state holds closures across abrupt loop exits.
CONTINUED_READER := nil
BROKEN_READER := nil

func captureAbruptExits() {
    global CONTINUED_READER
    global BROKEN_READER
    for i := 0; i < 5; i++ {
        if i == 0 {
            continue
        }
        value := i * 10
        func read() {
            return value
        }
        if i == 1 {
            CONTINUED_READER = read
            continue
        }
        BROKEN_READER = read
        break
    }
}

captureAbruptExits()
assert(CONTINUED_READER() == 10)
assert(BROKEN_READER() == 20)
print("break continue ok")
