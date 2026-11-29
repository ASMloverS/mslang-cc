import "basic/shared_log" as sharedLog
import "basic/greeter" as first
import "basic/greeter" as second
from "basic/greeter" import GREETING

assert(first is second)
assert(GREETING == "hello")
assert(sharedLog.entries == ["greeter"])
print("import_cache ok")
