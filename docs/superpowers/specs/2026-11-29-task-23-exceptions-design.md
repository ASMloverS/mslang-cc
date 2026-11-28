# 任务 23：异常系统设计

## 背景与目标

任务 23 以 `docs/tasks/23-exceptions.md` 和 `docs/language/04-exceptions.md` 为需求基线，交付完整的脚本异常系统：28 个内建异常类、零成本 `try`、顺序 `except` 分派、四种 `raise` 形式、显式与隐式链化、全路径 `finally`、traceback，以及现有运行时错误的脚本异常化。

当前 lexer/parser 已能生成 `MS_AST_TRY`、`MS_AST_EXCEPT_CLAUSE` 和 `MS_AST_RAISE`，`MsProto` 也预留了四字段异常表；编译器尚未处理这些 AST，VM 尚未执行异常指令。现有运行时错误主要以带类型前缀的字符串存入 `MsState.error`，VM 出错时直接丢弃帧。Windows MSVC Debug 基线为 18/18 CTests、252/252 脚本通过。

本任务不实现任务 25 的通用脚本继承、任务 26 的迭代异常协议、任务 42 的 Ctrl+C 注入或任务 43 的协程异常存留与重抛。

## 方案选择

1. 使用 `MsProto` 异常表和编译期 `finally` 副本。正常进入/退出 `try` 不执行额外指令，异常时才查表、捕获栈快照并展开。该方案满足零成本要求，采用。
2. 使用运行时处理器栈和单一 `finally` 主体。代码生成较简单，但每次进入 `try` 都有运行时开销，不采用。
3. 保留字符串错误，只补充捕获语法。无法提供异常对象、层级、链化和结构化 traceback，不采用。

## 异常类型与对象模型

新增 `src/object/ms_exception.h` 和 `src/object/ms_exception.c`。头文件 guard 为 `MSLANG_SRC_OBJECT_MS_EXCEPTION_H_`，自包含；实现负责内建类型初始化、异常实例构造与识别、属性访问、类型匹配、traceback 构造和未捕获异常格式化。

`MsExceptionId` 按任务文档顺序包含 28 个稳定标识。文件级静态表以 `{id, name, parentId}` 描述层级，初始化时创建 `MsClass` 对象、设置基类指针、写入 `MsState` 的固定类型表并注册全局名。异常类可被脚本全局赋值遮蔽；运行时代码始终通过固定类型表取内建类型，不依赖全局名反查。

现有 `MsClass` 增加内部 `base` 指针及遍历支持。本任务只用它构造内建异常层级，不开放脚本 `class X(Y)` 语法；任务 25 再复用该表示实现通用继承。

异常实例保持 `MS_TYPE_INSTANCE` 标签，并复用 `MsInstance.klass` 与普通动态属性表。具体布局以 `MsInstance` 为首成员扩展：

```c
struct MsException {
  struct MsInstance instance;
  struct MsObject* message;
  struct MsObject* cause;
  struct MsObject* context;
  struct MsObject* traceback;
};
```

`instance.header.type` 继续遵循当前对象模型，指向内建 `instance` 类型；实际异常类由 `instance.klass` 表示，不照搬任务早期草图中“`header.type` 指向异常 `MsType`”的假定。`message`、`cause`、`context` 初始为 nil，`traceback` 初始为 nil；四个固定字段均参与 GC 遍历，扩展布局参与对象大小与释放处理。

`msExceptionFromObject` 只接受实际异常实例，不把所有 `MS_TYPE_INSTANCE` 都强转为扩展布局。`msExceptionIsA` 沿异常类的 `base` 链匹配子类；普通实例、非异常类和非对象操作数均安全返回 false 或按调用约定抛 `TypeError`。

异常类调用只接受 0 或 1 个位置参数，不接受关键字参数；超限时抛 `TypeError`。普通异常消息限定为字符串或 nil，其他类型抛 `TypeError`，避免任务未定义的隐式转换；`SystemExit` 额外接受 int，以支持规定的进程退出码。裸类名 `raise ValueError` 通过同一构造路径零参实例化。

`message`、`__cause__`、`__context__`、`traceback` 经统一属性入口暴露为可读写属性；其他属性仍落入普通实例表。设置 `__cause__`/`__context__` 时只接受 nil 或 `BaseException` 实例，否则抛 `TypeError`。删除固定属性等价于重置为 nil；删除普通缺失属性仍抛 `AttributeError`。

`str(e)` 返回 `TypeName: message`，无消息时返回 `TypeName`。异常字符串格式化由异常模块提供，现有通用字符串转换入口识别异常实例后委托处理。

## traceback 表示与生命周期

`traceback` 直接保存为 GC 管理的 list，元素为 dict：

```ms
{
    "file": "example.ms",
    "line": 12,
    "function": "doWork",
}
```

帧顺序为最内层到最外层；模块顶层函数名为 `<module>`。每个条目包含字符串文件、机器字 int 行号和字符串函数名，行号从 1 开始。此表示满足任务对 list-of-dict 的约定，避免另建需要独立标记和释放的 C 对象图。

首次抛出且 `traceback` 为 nil 时，沿当前协程调用栈构造完整快照；已带非 nil traceback 的实例再次抛出时不追加、不重捕。构造过程中 list、dict、键和值按根栈纪律保护。脚本可读写该属性；若脚本重置为 nil，下一次普通 `raise` 可重新捕获，`MS_OP_RERAISE` 始终不修改 traceback。

未捕获输出包含异常标题和 traceback，并按 `__cause__` 优先、否则 `__context__` 的顺序展示链。链遍历时以对象身份检测循环，防止脚本构造循环链导致无限输出。任务 23 不增加 `__suppress_context__`。

## 异常表与指令

`MsTryBlock` 在现有四字段基础上扩展：

```c
#define MS_NO_SLOT 0xFFFFu

struct MsTryBlock {
  uint32_t pcStart;
  uint32_t pcEnd;
  uint32_t handlerPc;
  uint32_t finallyPc;
  uint16_t excSlot;
  uint16_t pendingSlot;
};
```

无 handler/finally 继续使用 `MS_PROTO_PC_NONE`，不用合法的 pc 0 作为哨兵。`excSlot` 保存当前正在分派或执行的异常；`pendingSlot` 保存异常路径 `finally` 完成后需要继续传播的异常。非 handler 覆盖区把 `excSlot` 设为 `MS_NO_SLOT`。

`msProtoAddTryBlock` 接收完整条目，构建器负责增长、释放和 dump。条目按最内层优先排列；查找首先使用精确保护区间，再用区间宽度和稳定次序保证嵌套确定性。异常表只读，运行时不修改。

保留 `MS_OP_RAISE`、`MS_OP_RERAISE`，新增 `MS_OP_EXCEPTION_MATCH`。`SETUP_TRY`/`POP_TRY` 仅保留为指令集规范中的编译期概念，不进入最终指令流，也不增加运行时 opcode 分派。

指令语义结合当前寄存器式局部槽实现：

- `MS_OP_RAISE A`：对槽 A 的对象执行普通抛出；类对象零参实例化，非 `BaseException` 实例或异常子类改抛 `TypeError`。
- `MS_OP_RERAISE A`：继续传播槽 A 的异常，不重复校验、链化或捕获 traceback。
- `MS_OP_EXCEPTION_MATCH A, Bx`：比较局部槽 A 的异常与局部槽 Bx 的捕获类型，压入 bool。Bx 为局部槽而不是常量池下标，使任意 `except` 表达式和普通名称遮蔽规则保持有效。类型不是 `BaseException` 类或其子类时抛 `TypeError`。

`except` 类型表达式先按普通表达式编译，结果写入编译器分配的隐藏局部槽，再执行匹配。多类型括号组由编译器逐项生成匹配和跳转链；不引入 tuple 运行时表示。裸 `except` 直接匹配固定内建 `Exception` 类型，不受脚本遮蔽全局 `Exception` 的影响。

## try/except 代码生成

编译器为每个函数维护 try 上下文栈。每个上下文记录 AST、受保护区间的起点和终点、隐藏异常槽、pending 槽、handler/finally 地址、出口跳转及嵌套关系。上下文内存经 `msAlloc/msRealloc/msFree` 管理，失败转为编译 OOM。

编译主 try 体前分配所需隐藏槽并记录 `pcStart`，正常结束时记录 `pcEnd`；不发射 setup/pop 指令。handler 入口由 VM 将异常写入 `excSlot`，并把求值栈恢复到该帧局部窗口末尾。

各 `except` 子句按源码顺序生成：

1. 求值类型表达式并存入隐藏槽，或选择裸 `except` 的内建 `Exception`。
2. 执行 `MS_OP_EXCEPTION_MATCH`，false 跳下一子句。
3. 进入子句词法作用域；有 `as` 时将 `excSlot` 绑定到该局部名字。
4. 编译子句体，正常出口经由本层 `finally` 的正常副本或跳到 after-try。
5. 所有子句均未命中时，有 `finally` 则先以 `MS_OP_MOVE` 把 `excSlot` 复制到 `pendingSlot`，再进入异常路径副本；否则执行 `MS_OP_RERAISE excSlot`。

当同一 try 同时有 except 和 finally 时，为整个 handler 分派与子句体覆盖区增加第二条异常表项。该项只指向本层异常路径 finally，并保留有效 `excSlot`，既保证子句体内异常执行 finally，也为隐式 `__context__` 提供判据。handler 自己产生的异常不得重新进入同一 handler。

## finally 与控制流

`finally` 体按任务规范复制为三类副本：

- 正常路径：try 体正常结束及每个命中的 except 子句正常结束时执行。
- 控制流路径：穿越本 try 的 `return`、`break`、`continue` 在关闭相应 upvalue 和执行原控制流之前执行。
- 异常路径：VM 把待传播异常写入 `pendingSlot` 后进入；副本正常落到底执行 `MS_OP_RERAISE pendingSlot`。

`MsFuncCtx` 的 try 上下文栈使控制流语句能找出所有被穿越的 finally，并按由内向外顺序内联。编译某个 finally 副本时暂时停用其所属 try 上下文，保证该 finally 内的 `return`/`break`/`continue` 不递归执行自己，只继续穿越更外层 try。

所有 finally 副本都布局在所属 try 的主保护区间和 handler 覆盖区间之外。try 体内的控制流语句先保存必要状态并跳到对应的 out-of-line 控制流副本，副本结束后才执行原控制流；正常副本从主区间或 handler 区间的结束之后开始。这样副本内抛出的新异常不会重新进入所属 try 的 handler 或再次执行同一 finally，只能由更外层守卫处理。

返回表达式和返回值数量先于 finally 求值并保存到隐藏局部槽，finally 完成后恢复并发射原返回指令；多返回值和尾调用均遵守这一顺序。finally 自身的 return 直接覆盖保存的原返回。break/continue 的原目标仍由现有 loop patch list 管理，控制流副本结束后发射进入这些 patch list 的原跳转。

异常路径 finally 中 return 会丢弃 `pendingSlot` 并返回；新异常从该副本位置重新查表，因此会覆盖原异常并进入适用的外层守卫。正常路径和控制流路径中的新异常同样按当前 pc 查表。嵌套 try 的异常路径只执行当前命中最内层 finally，随后重抛从副本位置继续向外展开，保证每层最多执行一次。

## 抛出、运行时错误接入与栈展开

新增 VM 内部统一入口：

```c
MsResult msVmRaise(MsState* L, struct MsCoroutine* co, struct MsObject* value);
MsResult msVmRaiseFmt(MsState* L, struct MsCoroutine* co, MsExceptionId id, const char* fmt, ...);
```

普通抛出先验证并实例化对象。只有首次抛出的新异常（traceback 为 nil）才参与隐式链化：若当前 pc 位于有效 `excSlot` 的 handler 覆盖区、处理中异常不是新异常自身，且新异常没有显式 cause，则把该槽中的异常设置为 `__context__`。显式 `raise ... from` 在普通抛出前设置 cause，不自动设置 context；重抛已有 traceback 的实例也不新增 context。随后按需捕获 traceback。

展开从当前帧向调用者逐帧进行：

1. 将求值栈恢复到当前帧局部窗口末尾，清除不再可到达的临时值。
2. 线性查找最内层命中异常表项。
3. 有匹配 handler 时写入 `excSlot`，设置 pc 并恢复分派。
4. 只有异常路径 finally 时写入 `pendingSlot`，设置 pc 并恢复分派。
5. 无表项时关闭该帧 upvalue、弹帧，并继续检查调用者；已弹出帧不再出现在后续 traceback 或 GC 活跃帧中。
6. 展开到本次 VM 调用边界仍无处理器时，把异常保留在 `MsState.error`，返回 `MS_ERROR_RUNTIME`，并恢复调用方记录的帧数和栈顶。

`msVmRaiseFmt` 构造内建异常并走同一入口。格式化或 traceback 构造 OOM 时不尝试再抛脚本异常，保留 `MS_ERROR_OOM`，避免 OOM 递归分配。

VM 分派中的运行时失败统一交给异常传播边界，不再立即 `msVmDiscardFrames`。现有 `msRaiseTypeError`、`msRaiseValueError`、`msRaiseRuntimeError`、`msRaiseAssertionError`、`msRaiseOSError` 产生脚本异常对象而非仅字符串。显式映射覆盖任务要求的：

- 除零：`ZeroDivisionError`。
- 类型与不可调用：`TypeError`。
- 未定义名称：`NameError`。
- 断言失败：`AssertionError`。
- 调用深度超限：`RecursionError`。
- 容器缺键、越界、缺失属性及既有标准库错误：按现有前缀和语义映射到 `KeyError`、`IndexError`、`AttributeError`、`ValueError`、`OSError` 等对应类型。

旧 C API 辅助函数可在没有活动 VM 帧时被嵌入方调用，因此它们只负责设置 `MsState.error`，不主动运行 VM 展开；活动 VM 在返回边界接管展开。`msErrorGet` 仍返回当前错误对象并清除状态。公共字符串提取/格式化路径对异常对象提供兼容的 `TypeName: message` 表示，既有嵌入诊断仍可读取；语法错误和 OOM 的现有结果码不变。

REPL 的普通运行时异常打印后清空错误并继续下一条输入；脚本、`-e` 和 REPL 顶层未捕获的 `SystemExit` 均终止对应解释器运行，不打印 traceback。nil 消息退出码为 0，int 消息按低位退出码处理，字符串消息写 stderr 并以 1 退出。其他顶层未捕获异常由统一格式化函数写 stderr，退出码为 1。

## GC 与所有权

`MsState` 新增固定内建异常类表。类表、当前错误异常和异常实例四字段全部纳入 GC 根或对象遍历；`MsClass.base` 同样遍历。traceback list/dict/string/int 全走常规 GC，无额外堆对象所有权。

VM 栈槽、隐藏局部槽和 `MsState.error` 是传播期间的主要根。C 局部跨越任何可能分配或触发 GC 的调用时使用根栈，恢复根深度必须覆盖成功和失败路径。异常表、编译器上下文和格式化临时缓冲区均只经 `msAlloc/msRealloc/msFree` 管理，并由各自模块释放。

## 测试策略

严格采用 TDD。先新增 `tests/ms/exception/` 验收脚本并确认因“语句未实现/opcode 未实现”失败，再按对象模型、基本捕获、传播、finally、链化/traceback、错误接入分组转绿。既有 C 单元测试继续覆盖 Proto 扩展、opcode 元数据、对象布局和 GC 细节；任务 09 后的语言行为一律用 MS 脚本验收。

脚本测试覆盖：

- `try_except_basic.ms`：基本捕获、as 绑定、消息读写、str、try/finally、无异常路径。
- `except_matching.ms`：顺序、子类、多类型、裸 except 及 SystemExit/KeyboardInterrupt 排除、动态类型表达式和名称遮蔽。
- `raise_forms.ms`：实例、裸类、已有实例重抛、非法抛出对象、非法 from、构造参数校验。
- `chaining.ms`：cause、context、显式链优先、链属性写回及循环安全所需的合法结构。
- `finally.ms`：正常、except、无匹配传播、return、多返回、尾调用、break、continue、嵌套与覆盖规则。
- `propagation.ms`：跨三层函数展开、各层 finally 顺序、upvalue 关闭、无匹配继续上抛。
- `hierarchy.ms`：28 个类名与代表性父类匹配。
- `runtime_errors.ms`：除零、类型、名称、断言、递归及受影响的容器/属性错误可被对应 except 捕获。
- `traceback.ms`：list-of-dict 结构、帧顺序、文件/行号/函数名、重抛保持原快照和 GC 压力下存活。
- `uncaught_top.ms`：利用现有 `.exit`、`.err` companion 自动验证非零退出、`ValueError: boom`、traceback 和链式输出，无需人工验收。
- `system_exit.ms`：用 companion 分别验证 nil/int/string 消息、退出码和无 traceback。
- REPL 恢复用例：普通异常后继续，SystemExit 退出。

验收前运行 static Debug、static Release、shared Debug 的构建、CTest 和完整脚本测试；执行相关头文件独立 MSVC `/W4 /WX` 编译探针、`python tools/check_build_artifacts.py .`、`git diff --check` 和完整 diff 审查。探针从 `build/` 内运行且全部输出留在 `build/`。本机只声明 Windows 实际验证结果，不宣称 Linux、macOS 或 ASAN 已验证。

通过后更新任务状态与实施记录，从主 Worktree 非快进合并到 `main`，在 `main` 重跑 Debug CTests、完整脚本和卫生检查，再删除任务 Worktree 与本地开发分支，不推送远端。
