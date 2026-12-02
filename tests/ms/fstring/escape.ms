value := 41
assert(f"{{}}" == "{}")
assert(f"{{{value}}}" == "{41}")
assert(f"{{{{" == "{{")
assert(f"}}}}" == "}}")
assert(f"line\n\t\u4e2d" == "line\n\t中")
assert(f"中文{value}🙂" == "中文41🙂")
print("escape ok")
