values := [0, 1.5, true, nil, "text", [1, "x"], {"a": 1}]
for i := 0; i < len(values); i++ {
    value := values[i]
    assert(fmt.sprintf("%v", value) == str(value))
}
assert(fmt.sprintf("%s", "text") == "text")
assert(fmt.sprintf("%s %% %v", "text", 7) == "text % 7")
print("sprintf verbs ok")
