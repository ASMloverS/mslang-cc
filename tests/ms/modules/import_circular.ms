import "cycle/cycle_a" as cycleA

assert(cycleA.definedBefore == 41)
assert(cycleA.definedAfter == 42)

attempt := 0
while attempt < 2 {
    try {
        import "cycle_hard/hard_a"
        assert(false, "hard circular import must fail")
    } except AttributeError as error {
        assert("later" in error.message)
    }
    attempt += 1
}
print("import_circular ok")
