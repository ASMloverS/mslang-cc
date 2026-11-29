import "strings"

import "../../fixtures/modules/basic/shared_log" as sharedLog

assert(strings.toUpper("a") == "A")
assert(sharedLog.entries == [])
print("import_builtin_priority ok")
