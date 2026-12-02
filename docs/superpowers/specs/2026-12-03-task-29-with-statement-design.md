# 任务 29：with 语句设计

## 背景与目标

任务 29 以 `docs/tasks/29-with-statement.md` 为已批准的需求基线，交付 mslang `with` 语句的编译与运行支持。实现覆盖单管理器、可空 `as` 绑定、正常与异常退出、异常吞没、嵌套 LIFO、`return`/`break`/`continue` 穿越、协议错误以及 `__exit__` 自身抛异常。本任务不增加逗号并列管理器语法，不新增 with 专用运行时栈，不改变任务 23 的异常对象和 traceback 表示。

## 方案选择

1. 编译期脱糖并复用 `MsTryBlock` 异常表与 finally 控制流副本机制，采用。展开路径唯一，with 进入无运行时登记开销，混合嵌套顺序可由同一上下文栈保证。
2. 新增 VM with 栈及专用进入/退出指令。会形成第二套异常展开机制并增加运行时登记成本，不采用。
3. 为 with 单独建立控制流 epilogue 栈。与既有 finally completion 机制重复，且混合嵌套需要额外同步，不采用。

## 当前实现适配

parser 与 AST 已实现 `MS_AST_WITH`，实际字段为 `withStmt.context`、`name`、`nameLen` 和 `body`，本任务不修改语法或 AST。编译器已有 `msCompilerAllocHiddenLocal`、`msCompilerBindName`、`msProtoAddTryBlockEntry` 和 `MsTryContext` completion 队列；文档中的假定接口名均映射到这些实际设施。

当前 `MsTryContext` 只把 finally 块视为控制流清理层，`return` 只在没有 finally 时使用尾调用。实现时将上下文扩展为可表示 finally 或 with 的清理层，并让查找、排队和逐层续传同时识别两者。finally 仍编译既有 AST 副本；with 层发射固定的 nil 三参退出调用。禁止 with 内的 return 走会绕过退出调用的尾调用，返回值先存入清理层自己的隐藏槽，再由内向外传播。

## 编译与异常路径

每个 with 分配管理器、`__exit__` 绑定方法和异常对象隐藏槽。管理器表达式只求值一次；先以 `GET_ATTR` 绑定 `__exit__`，再以 `LOAD_METHOD`/`CALL_METHOD 0` 调用 `__enter__`。`as` 目标通过常规定名路径声明在 with 所在作用域，块结束后仍可见；无 `as` 时丢弃进入值。

with 体对应一个只有 `handlerPc` 和 `excSlot` 的 `MsTryBlock` 保护项。正常路径调用 `__exit__(nil, nil, nil)` 并无条件丢弃结果。异常路径由新增 `MS_OP_EXC_INFO` 从 `excSlot` 压入异常类对象、异常实例和 traceback，再以三个位置参数调用绑定 `__exit__`；既有 `JUMP_IF_TRUE` 负责真值判断，真值汇合到 after，假值执行 `RERAISE` 并保持原 traceback。

handler 覆盖区登记无 handler/finally 入口、仅携带 `excSlot` 的守卫项，使 `__exit__` 内抛出的新异常经任务 23 的隐式 `__context__` 机制关联原异常并向外传播。实现时把 active-exception 查找从仅当前帧扩展为按调用帧由内向外查找，使 `__exit__` 方法帧中的 raise 能看到调用方守卫项。正常收尾与控制流副本中的 `__exit__` 异常同样直接覆盖原控制流。嵌套 with 由保护项和清理上下文自然形成外到内进入、内到外退出；内层吞异常后，外层走正常路径。

## VM 指令与内存

在 opcode 枚举末尾追加 `MS_OP_EXC_INFO`，使用 ABC 编码，A 为异常局部槽，压入三个值。当前任务 28 后为 79 条，追加后为 80 条，满足任务预算；同步指令名称、格式元数据及 C 测试，不重排既有指令编号。

异常类对象直接取自异常实例的类型信息，不经过可被脚本遮蔽的 `type()`。traceback 复用 `msExceptionCaptureTraceback` 的既有惰性物化结果；异常对象在物化期间由帧隐藏槽保持为 GC 根，调用可能分配或执行脚本代码后刷新 VM 帧/栈指针。非法槽内容按内部 VM 错误处理，Release 不产生未定义行为。所有新增编译与运行路径遵循统一 OOM、栈深统计和 `msCloseState` 分配归零约定。

## 测试与验收

采用 TDD：先确认未修改基线，再添加会因缺少 `MS_AST_WITH` 编译支持而失败的 `tests/ms/with/` 脚本，以及 opcode、编译字节码和 VM 异常参数的既有 C 测试。脚本覆盖任务列出的 basic、exception_args、suppress、nested、control_flow、exit_raises 和协议负例；使用内建 `assert` + `print`，负例以 `.exit` 声明退出码 1。

最终在 worktree 内执行 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整 `run_tests.py`，另做头文件自包含、格式、行宽、构建产物和 `git diff --check` 检查。审查完整 diff，范围内缺陷先补红灯回归再修复。只标记实际执行的验收项；Linux、macOS 和不可用的 sanitizer 明确记录为未验证。验证完成后合并非快进提交到 `main`，在 `main` 复测，再删除开发分支和 worktree，不推送远端。
