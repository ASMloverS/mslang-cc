import "./shared_log"

sharedLog.entries.append("greeter")
GREETING := "hello"

func greet(name) {
    return GREETING + ", " + name
}
