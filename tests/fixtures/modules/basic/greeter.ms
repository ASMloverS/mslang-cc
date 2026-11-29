import "./shared_log" as sharedLog

sharedLog.entries.append("greeter")
GREETING := "hello"

func greet(name) {
    return GREETING + ", " + name
}
