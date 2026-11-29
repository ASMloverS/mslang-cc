import "./cycle_a" as cycleA

before := cycleA.definedBefore

func delayed() {
    return cycleA.definedAfter
}
