// After task 36 delivers the formal os module, migrate these placeholder
// os["args"] assertions to os.args.
assert(len(os["args"]) == 4)
assert(os["args"][0] == "tests/ms/cli/script_args.ms")
assert(os["args"][1] == "alpha")
assert(os["args"][2] == "beta gamma")
assert(os["args"][3] == "-x")
print("script args ok")
