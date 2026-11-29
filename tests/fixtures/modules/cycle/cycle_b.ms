import "./cycle_a"

before := cycleA.definedBefore

func delayed() {
    return cycleA.definedAfter
}
