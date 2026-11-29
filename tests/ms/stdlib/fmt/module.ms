import "fmt"

assert(fmt.__name__ == "fmt")
assert(fmt.__doc__ == "formatted output (printf/sprintf/fprintf)")
assert(hasattr(fmt, "sprintf"))
assert(fmt.sprintf("hello") == "hello")
assert(fmt.sprintf("100%%") == "100%")
print("module ok")
