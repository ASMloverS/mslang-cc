func rejectBigListIndex() {
    values := [1, 2]
    try {
        value := values[2 ** 70]
        print(value)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectBigRangeBound() {
    try {
        values := range(2 ** 70)
        print(values)
    } except OverflowError {
        return
    }
    assert(false)
}

func rejectBigSliceIndex() {
    values := [1, 2]
    try {
        value := values[2 ** 70:]
        print(value)
    } except OverflowError {
        return
    }
    assert(false)
}

class HugeLength {
    func __len__(self) {
        return 2 ** 70
    }
}

func rejectBigLength() {
    try {
        value := len(HugeLength())
        print(value)
    } except OverflowError {
        return
    }
    assert(false)
}

rejectBigListIndex()
rejectBigRangeBound()
rejectBigSliceIndex()
rejectBigLength()
print("ok: bigint checked narrowing")
