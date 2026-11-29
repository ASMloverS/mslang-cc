import "strings"

import "basic/shared_log" as sharedLog
import "guarded/tool"
import "namecheck/named"

assert(__name__ == "__main__")
assert(strings.contains(__file__, "tests/ms/modules/import_main.ms"))
assert(sharedLog.entries == ["namecheck/named"])
print("import_main ok")
