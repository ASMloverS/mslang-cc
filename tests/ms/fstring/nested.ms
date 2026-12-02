value := 7
width := 8
precision := 2
assert(f"{value:{width}d}" == "       7")
assert(f"{value:{(lambda: 8)()}d}" == "       7")
assert(f"{value:{"8:d":.1s}}" == "7       ")
assert(f"{value:{"{"}>5}" == "{{{{7")
assert(f"{value:{"}"}>5}" == "}}}}7")
assert(f"{3.14159:.{precision}f}" == "3.14")
assert(f"{value:{width:>{1}}}" == "7       ")
assert(f"{value:{{>5}" == "{{{{7")
assert(f"{value:}}>5}" == "}}}}7")
assert(f"outer {f"inner {value:04d}"}" == "outer inner 0007")
assert(f"{f"{value + 1}"}" == "8")
func render(width) {
    value := 9
    return f"{value:{width}d}"
}
assert(render(4) == "   9")
func shadow() {
    width := 3
    return f"{value:{width}d}"
}
assert(shadow() == "  7")
print("nested ok")
