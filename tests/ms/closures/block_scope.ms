// Test-only module state holds closures beyond their defining blocks.
IF_READER := nil
BARE_READER := nil

func captureBlocks() {
    global IF_READER
    global BARE_READER
    if true {
        value := 42
        func readIf() {
            return value
        }
        IF_READER = readIf
    }
    {
        value := 77
        func readBare() {
            return value
        }
        BARE_READER = readBare
    }
    assert(IF_READER() == 42)
    assert(BARE_READER() == 77)
}

captureBlocks()
assert(IF_READER() == 42)
assert(BARE_READER() == 77)
print("block scope ok")
