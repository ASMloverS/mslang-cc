func collect(values) {
    result := []
    for value in values {
        result.append(value)
    }
    return result
}
assert(str(type(range(5))) == "<type 'range'>")
assert(len(range(5)) == 5)
assert(collect(range(5)) == [0, 1, 2, 3, 4])
assert(collect(range(2, 8)) == [2, 3, 4, 5, 6, 7])
r := range(0, 10, 3)
assert(len(r) == 4)
assert(r[0] == 0 and r[1] == 3 and r[-1] == 9)
assert(collect(r) == [0, 3, 6, 9])
assert(collect(r) == [0, 3, 6, 9])
negative := range(5, 0, -2)
assert(len(negative) == 3)
assert(negative[0] == 5 and negative[-1] == 1)
assert(collect(negative) == [5, 3, 1])
assert(len(range(3, 3)) == 0)
assert(collect(range(3, 1)) == [])
zeroStep := false
try {
    range(1, 10, 0)
} except ValueError {
    zeroStep = true
}
assert(zeroStep)
boolArgument := false
try {
    range(true)
} except TypeError {
    boolArgument = true
}
assert(boolArgument)
outOfRange := false
try {
    r[4]
} except IndexError {
    outOfRange = true
}
assert(outOfRange)
immutable := false
try {
    r[0] = 1
} except TypeError {
    immutable = true
}
assert(immutable)
deleteRejected := false
try {
    del r[0]
} except TypeError {
    deleteRejected = true
}
assert(deleteRejected)
indexType := false
try {
    r["0"]
} except TypeError {
    indexType = true
}
assert(indexType)
print("range ok")
