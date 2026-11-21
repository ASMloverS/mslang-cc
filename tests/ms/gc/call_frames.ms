func visit(depth, value) {
    if depth == 0 {
        return value[0]
    }
    for i := 0; i < 200; i++ {
        garbage := [depth + 5000, i + 6000]
        text := "frame-abcdefghijklmnopqrstuvwxyz0123456789" + "ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210"
        assert(garbage[0] == depth + 5000)
        assert(len(text) == 78)
    }
    result := visit(depth - 1, [depth - 1])
    assert(value[0] == depth)
    return result + value[0]
}
result := visit(64, [64])
assert(result == 2080)
print("gc call frames ok")
