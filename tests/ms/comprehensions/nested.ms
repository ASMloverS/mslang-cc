grid := [[1, 2], [3]]
assert([[y * y for y in row] for row in grid] == [[1, 4], [9]])
assert([y for row in grid for y in [value * 2 for value in row]] == [2, 4, 6])
assert([[[x for x in row] for row in matrix] for matrix in [grid]] == [[[1, 2], [3]]])
assert([[x + offset for x in row] for row in grid for offset in [10]] == [[11, 12], [13]])
print("nested ok")
