import "strings"

import "basic/shared_log" as sharedLog
import "basic/greeter"
import "basic/pkg"
import "basic/pkg/sub"
import "basic/dual/both"

assert(greeter.greet("mslang") == "hello, mslang")
assert(pkg.packageValue == 7)
assert(sub.value == 9)
assert(both.kind == "file")
assert(sharedLog.entries == ["greeter", "sibling", "sub"])
assert(greeter.__name__ == "basic/greeter")
assert(strings.contains(greeter.__file__, "tests/fixtures/modules/basic/greeter.ms"))
print("import_paths ok")
