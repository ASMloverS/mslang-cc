# 任务 13：函数与调用设计

## 背景与目标

任务 13 以 `docs/tasks/13-functions-calls.md` 为需求基线，交付函数定义、匿名函数、完整参数绑定、关键字调用、多值返回与尾调用。函数继续作为一等值使用现有 `MS_TYPE_FUNCTION` 和 `MS_TYPE_C_FUNCTION`，闭包、方法、容器成员语义、异常对象和协程调度仍属于后续任务。

当前编译器已经能生成基础函数与 lambda 子 Proto，并发射 `MAKE_FUNCTION`、`MAKE_LAMBDA` 和位置参数 `CALL`；VM 已有精确参数个数匹配的帧建立、C 函数调用和返回路径。默认参数、可变参数、`CALL_KW`、`TAIL_CALL` 以及两条构造函数指令的运行时尚未实现。当前 `MsState.cKeywordCount` 与 `print` 已采用任务 13 要求的关键字计数和交错 `argv` 约定，本任务接通 VM 即可，不重写内建函数。

干净基线为 Windows MSVC Debug 下 14/14 CTests 与 66/66 ms 脚本通过。

## 方案选择

采用“现有模块内扩展 + 协程级 scratch + 两阶段参数绑定”。编译器继续负责子 Proto、参数元数据和调用指令形状；`ms_function` 负责函数对象与纯参数绑定；VM 负责栈布局、帧复用和 C 函数调用约定。

不拆出新的调用运行时模块，因为现有 `ms_function` 与 `ms_vm` 已具备对应职责，新增跨模块接口只会扩大本任务改动面。也不直接在调用栈原地绑定，因为栈扩容可能移动实参地址，且默认填充、可变参数打包和关键字处理会覆盖尚未读取的实参。scratch 先保存完整绑定结果，再一次写入帧窗口，可保持失败路径和尾调用的一致性。

## Proto 与函数对象

`MsProto` 追加 `paramNames` 与 `defaultCount`。`paramNames` 仅保存普通参数名，数组由 Proto 拥有并在 builder 销毁、构建失败和 `msProtoFree` 中释放；字符串对象仍由 heap 拥有。`paramCount` 不含 `*args` 与 `**kwargs`，后两者依次占据普通参数后的局部槽位，普通局部变量排在其后。

`MsFunction` 追加 `defaults` 与 `defaultsLen`。`msNewFunction` 创建空 defaults 的函数对象，`MAKE_FUNCTION`/`MAKE_LAMBDA` 将定义点已经求值的默认值数组所有权移交给函数对象。对象释放路径负责释放 defaults 数组本身，不释放 heap 中的默认对象。可调用判定仅接受 MS 函数和 C 函数。

函数名错误消息使用 `proto->name`。lambda 名为 `<lambda>`，`isAsync` 保留在 Proto 中，调用时报告带 `(v0.3)` 的指定 RuntimeError。

## 编译器生成

普通参数、默认参数、`*args`、`**kwargs` 按 parser 已验证的顺序写入子 Proto 元数据和局部槽位。默认参数必须集中在普通参数尾部，parser 与编译器均以 E313 拒绝默认参数后的必需普通参数。位置实参数 n 与关键字实参数 k 分别独立限制为 n≤255、k≤65535，超限均报 E312；同一调用点的字面关键字不得重复。嵌套函数引用外层局部继续由现有名字解析报告 E310，不引入 upvalue。

编译函数定义时先构建子 Proto，再回到外层按声明顺序编译默认表达式，最后发射 `MAKE_FUNCTION` 或 `MAKE_LAMBDA`。MAKE 指令的栈增量为 `1 - defaultCount`，函数声明随后复用现有全局或局部名字绑定。默认值表达式因此只在定义点执行一次。

调用编译依次生成 callee、位置实参和关键字值。无关键字时发射 `CALL`；有关键字时创建元素为 `MsString` 的 list 常量，按压栈顺序保存名字并发射 `CALL_KW A=n, Bx=表下标`。两条调用路径只把实参数和 callee 替换为一个结果，保持编译期栈深一致。

`return` 无值时加载 nil，单值时直接返回，多值时发射 `BUILD_LIST n` 后返回。仅当返回值表达式本身是调用节点时，将该调用的最终操作码改为 `TAIL_CALL`。其 `Bx=0` 表示位置调用；关键字调用使用 `Bx=namesIndex+1`，VM 读取 `Bx-1`，不预留 nil 常量池槽位。`namesIndex==65535` 时无法加一，编译器报 E309 Proto 大小错误。普通调用和 C 函数的关键字约定不变。函数末尾继续由现有逻辑补 nil 返回。

## 参数绑定与调用栈

`MsCallArgs` 提供位置参数、关键字名和关键字值的只读视图。`msFunctionBindArgs` 将结果写入调用方提供的 scratch 槽数组，依次完成：

1. 绑定可容纳的位置参数，无 `*args` 时拒绝多余位置参数。
2. 线性匹配普通参数名，检测位置与关键字或关键字之间的重复绑定；未匹配名字进入 `**kwargs`，无该参数时报告未知关键字。
3. 对未填普通参数按尾部默认值区间填充共享引用，缺参时报告参数名。
4. 始终创建 `*args` list 和 `**kwargs` dict（声明了对应参数时），包括空收集。

绑定期间需要保留的中间 heap 对象立即写入协程栈或 scratch 根区；所有新增存储经 `msAlloc`/`msRealloc` 管理并在失败路径释放。scratch 挂在 `MsCoroutine` 上，按需增长并随协程销毁，避免每次调用单独分配槽数组。固定大小的 filled 位图覆盖最多 256 个普通参数，不使用 VLA。

普通 MS 函数调用先验证调用深度和帧布局，再绑定 scratch，确保目标窗口与求值栈容量，最后写回局部槽、补 nil 并压帧。写回前重新取得可能因扩容而变化的栈地址。参数错误、非可调用对象和 async 调用均恢复统一错误状态；帧深度达到 1000 时报告 `RecursionError: maximum recursion depth exceeded`。

`RETURN` 保留当前语义：返回值替代 callee 与实参区域，恢复原调用方。无显式返回的函数由编译器补 nil 返回。

## 关键字、尾调用与 C 函数

`CALL_KW` 从当前 Proto 常量池读取字符串 list，逐项校验元素类型与栈上关键字值数量，然后复用同一绑定入口。普通与关键字 C 调用都为每次回调分配独立的稳定 `argv` 副本：普通调用复制 n 个位置值，关键字调用复制位置值并重排为“位置值 + 名字/值交错对”。因此回调在同一协程重入并导致求值栈或 scratch 扩容时，原 `argv` 仍然有效；它不借用 `co->stack` 或 scratch。VM 设置 `argc=n+2k` 和 `cKeywordCount=k`，回调结束后无论成功失败均恢复旧计数并释放该次副本，嵌套调用不会继承错误关键字状态。

MS 函数的 `TAIL_CALL` 复用当前帧：先完成 scratch 绑定，再回收当前窗口并写入新参数，保留帧对象而重置 Proto、pc、upvalue 与局部窗口，调用深度不增长。C 函数尾调用沿用普通 C 调用，成功后把结果作为当前函数返回值直接拆除当前帧。任务 14 只需在复用前加入 upvalue 关闭，不改变本任务的参数布局。

MAKE 指令从常量池取得子 Proto，创建函数对象并接管栈顶默认值数组；lambda 除诊断操作码外走同一路径。非法常量、栈形状和参数元数据属于 VM 不变量错误，继续走现有带源码位置的运行时错误路径。

## 错误与资源管理

面向脚本的参数错误使用任务文档指定的 TypeError 文本，包括非可调用对象、位置参数过多、缺参、重复绑定和未知关键字。递归与 async 调用使用指定前缀和文本。内建 C 函数错误继续经 `msVmPropagatedErrorAt` 包装源码位置。

Proto 参数名数组、函数 defaults、协程 scratch、list/dict 打包存储都有唯一所有者。编译失败、绑定失败、栈或帧扩容失败、C 函数返回 NULL 时均保持既有错误码并恢复入口栈状态。扩展现有逐点 OOM fixture，覆盖新增参数名、名表、scratch 和打包分配，最终断言关闭状态后无存活块。

## 测试与验收

新增 `tests/ms/functions/`，以脚本先行的小步 TDD 覆盖：

- 基础定义与调用、一等值、嵌套调用、递归与隐式 nil 返回；
- 默认参数定义时一次求值、省略组合和可变默认值共享；
- 关键字乱序、位置/关键字混用及 `print` 的 `sep`/`end`；
- `*args`、`**kwargs`、空收集和全组合参数；脚本以 `str(...)` 断言 list/dict 内容，C 测试直接逐元素/逐条检查，因为下标表达式属于任务 16；
- 零值、单值、多值返回与解包；
- lambda、尾调用深互递归、非尾递归上限和 async 调用错误；
- 全部运行负例的退出码与错误片段，以及默认顺序、重复字面关键字和外层局部引用的编译负例。

必要地更新现有 C 测试中已经改变的旧占位行为，并补充 Proto 元数据、调用指令形状、默认值所有权、绑定边界、尾调用和 OOM 回归。最终在独立 worktree 内执行 Debug 与 Release 构建、完整 CTest、直接 `python run_tests.py`、`git diff --check` 和根产物检查。当前环境不声称 Linux/macOS 或 ASAN 验证。只勾选实际通过的任务 13 验收项并更新任务索引。
