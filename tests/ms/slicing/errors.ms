class Box {
    func __getitem__(self, key) {
        return key
    }
}

caught := false
try {
    xs := [0, 1, 2]
    xs[::0]
} except ValueError {
    caught = true
}
assert(caught)

caught = false
try {
    xs := [0, 1, 2]
    xs[1.5:]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    xs := [0, 1, 2]
    xs[0:"a"]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    xs := [0, 1, 2]
    xs[::false]
} except TypeError {
    caught = true
}
assert(caught)

mapping := {"a": 1}
caught = false
try {
    mapping[1:2]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    Box()[1:2]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    range(3)[1:2]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    text := "abc"
    text[0:1] = "x"
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    text := "abc"
    del text[0:1]
} except TypeError {
    caught = true
}
assert(caught)

caught = false
try {
    xs := [0, 1]
    xs[3]
} except IndexError {
    caught = true
}
assert(caught)

caught = false
try {
    "héllo"[99]
} except IndexError {
    caught = true
}
assert(caught)

caught = false
try {
    xs := [0, 1]
    xs[:] = 42
} except TypeError {
    caught = true
}
assert(caught)
print("slicing errors ok")
