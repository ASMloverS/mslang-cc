text := "a界🙂"
characters := []
for character in text {
    characters.append(character)
}
assert(characters == ["a", "界", "🙂"])
index := 0
for character in text {
    assert(character == text[index])
    index += 1
}
assert(index == 3)
for character in "" {
    assert(false)
}
print("for str ok")
