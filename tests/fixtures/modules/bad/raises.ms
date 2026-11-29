import "../basic/shared_log"

sharedLog.entries.append("raises")
raise ValueError("module boom")
