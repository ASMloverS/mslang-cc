definedBefore := 41

import "./cycle_b" as cycleB

definedAfter := 42
assert(cycleB.before == 41)
assert(cycleB.delayed() == 42)
