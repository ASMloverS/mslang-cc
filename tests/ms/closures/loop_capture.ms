// Test-only module state holds closures from individual iterations.
FIRST_LOOP := nil
SECOND_LOOP := nil
FIRST_BLOCK := nil
SECOND_BLOCK := nil

func captureLoops() {
    global FIRST_LOOP
    global SECOND_LOOP
    global FIRST_BLOCK
    global SECOND_BLOCK
    for i := 0; i < 2; i++ {
        iteration := i * 10
        func readLoop() {
            return i
        }
        func readBlock() {
            return iteration
        }
        if i == 0 {
            FIRST_LOOP = readLoop
            FIRST_BLOCK = readBlock
        } else {
            SECOND_LOOP = readLoop
            SECOND_BLOCK = readBlock
        }
    }
}

captureLoops()
assert(FIRST_LOOP() == 2)
assert(SECOND_LOOP() == 2)
assert(FIRST_BLOCK() == 0)
assert(SECOND_BLOCK() == 10)
print("loop capture ok")
