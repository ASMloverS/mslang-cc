import "fmt"

fmt.extra = 1
assert(fmt.extra == 1)
fmt.extra = 2
assert(fmt.extra == 2)
print("module_writable ok")
