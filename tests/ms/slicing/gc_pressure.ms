for i := 0; i < 3000; i++ {
    prefix := "abcdefghijklmnopqrstuvwxyz0123456789" + "ABCDEFGHIJKLMNOPQRSTUVWXYZ9876543210"
    values := [prefix + "a", prefix + "b", prefix + "c", prefix + "d"]
    reversed := values[::-1]
    assert(reversed[0] == prefix + "d")
    values[:] = values
    values[::2] = [prefix + "x", prefix + "y"]
    assert(values[0] == prefix + "x")
    assert(values[2] == prefix + "y")
    del values[1::2]
    assert(values == [prefix + "x", prefix + "y"])
}
print("slicing gc pressure ok")
