// Test-only module state holds a closure while nested calls grow the stack.
STACK_READER := nil

func growStack(depth) {
    if depth == 0 {
        return 0
    }
    return growStack(depth - 1) + 1
}

func captureAndGrow() {
    global STACK_READER
    value := 41
    func readAndIncrement() {
        value += 1
        return value
    }
    STACK_READER = readAndIncrement
    assert(growStack(80) == 80)
    assert(readAndIncrement() == 42)
}

captureAndGrow()
assert(STACK_READER() == 43)
print("stack growth ok")
