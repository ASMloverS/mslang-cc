import "strings"

import "basic/shared_log" as sharedLog

try {
    import ""
    assert(false, "empty import must fail")
} except ImportError {
    pass
}

try {
    import "no/such/module"
    assert(false, "missing import must fail")
} except ImportError as error {
    assert(strings.contains(error.message, "no/such/module"))
}

try {
    from "basic/greeter" import noSuchName
    assert(false, "missing attribute must fail")
} except AttributeError as error {
    assert(strings.contains(error.message, "noSuchName"))
}

attempt := 0
while attempt < 2 {
    try {
        import "bad/raises"
        assert(false, "raising import must fail")
    } except ValueError as error {
        assert(error.message == "module boom")
    }
    attempt += 1
}
assert(sharedLog.entries == ["greeter", "raises", "raises"])
print("import_errors ok")
