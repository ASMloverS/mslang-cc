left, right := "ab"
assert(left == "a" and right == "b")
first, *rest := range(4)
assert(first == 0 and rest == [1, 2, 3])
sums := []
for left, right in [[1, 2], [3, 4]] {
    sums.append(left + right)
}
assert(sums == [3, 7])
notEnough := false
try {
    left, right := [1]
} except ValueError {
    notEnough = true
}
assert(notEnough)
tooMany := false
try {
    left, right := [1, 2, 3]
} except ValueError {
    tooMany = true
}
assert(tooMany)
print("for unpack ok")
