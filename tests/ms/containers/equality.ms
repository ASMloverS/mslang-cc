leftList := [1, [2, "x"]]
rightList := [1, [2, "x"]]
assert(leftList == rightList)
assert(not (leftList != rightList))
assert(leftList != [1, [2]])
assert(leftList != [1, [2, "y"]])
assert(leftList != [1])

leftMap := {"outer": [1, [2, "x"]], "other": 3}
rightMap := {"other": 3, "outer": [1, [2, "x"]]}
assert(leftMap == rightMap)
assert(not (leftMap != rightMap))
assert(leftMap != {"other": 3, "outer": [1, [2, "y"]]})
assert(leftMap != {"other": 3, "changed": [1, [2, "x"]]})
assert(leftMap != {"outer": [1, [2, "x"]]})
assert(leftList != leftMap)
assert(not (leftList == leftMap))

assert(leftList == [1, [2, "x"]])
assert(rightList == [1, [2, "x"]])
assert(leftMap == {"outer": [1, [2, "x"]], "other": 3})
assert(rightMap == {"other": 3, "outer": [1, [2, "x"]]})

sameList := [1, [2]]
sameListAlias := sameList
assert(sameList == sameListAlias)
assert(not (sameList != sameListAlias))
sameMap := {"key": [1]}
sameMapAlias := sameMap
assert(sameMap == sameMapAlias)
assert(not (sameMap != sameMapAlias))
print("equality ok")
