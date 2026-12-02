import "fmt"

assert(f"{255:x}" == fmt.sprintf("%x", 255))
assert(f"{3.14159:.2f}" == fmt.sprintf("%.2f", 3.14159))
assert(f"{42:08d}" == fmt.sprintf("%08d", 42))
assert(f"{255:#x}" == fmt.sprintf("%#x", 255))
assert(f"{"中文x":.2s}" == fmt.sprintf("%.2s", "中文x"))
assert(f"{"ab":>5}" == fmt.sprintf("%5s", "ab"))
print("parity ok")
