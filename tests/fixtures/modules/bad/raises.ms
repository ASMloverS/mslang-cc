import "../basic/shared_log" as sharedLog

sharedLog.entries.append("raises")
raise ValueError("module boom")
