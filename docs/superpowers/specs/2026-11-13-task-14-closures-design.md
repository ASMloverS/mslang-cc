# 任务 14：闭包与 upvalue 设计

## 背景与目标

任务 14 以 `docs/tasks/14-closures.md` 为需求与语义基线，交付词法作用域下按引用捕获的闭包。内层 `func` 与 `lambda` 均可直接读写外层局部变量，无需 `nonlocal`；多个闭包可共享变量，外层返回后变量继续存活。循环变量保持单次循环单一绑定，循环体块内声明的捕获变量则按迭代关闭并相互独立。

当前代码已有 `MsLocal.isCaptured`、`MsFunction.upvalues` 和 `MsCallFrame.upvalues` 等预留字段，但编译器仍以 E310 拒绝外层局部引用，VM 尚未执行 upvalue 指令。实现应复用任务 13 的调用与参数绑定约定，不改变函数调用栈布局。

## 方案选择

采用 Lua 式“每协程 open upvalue 有序链表 + 关闭后自有存储”。open 节点按求值栈槽地址降序排列，同一槽位的捕获复用同一节点；块或帧退出时把当前值复制到节点自身，并将 `location` 重定向到该存储。

不采用每帧 upvalue 数组加惰性复制，因为 open 期间的多个闭包仍需额外间接层才能共享写入。也不采用所有局部变量预先装箱，因为这会让未捕获变量承担堆分配和间接访问成本。所选方案只让实际被嵌套函数引用的局部变量付出 upvalue 代价，并天然满足共享与逃逸语义。

## 对象、元数据与所有权

新增 `src/vm/ms_upvalue.{h,c}`。`struct MsUpvalue` 是纯内部引用计数结构，不增加 `MsTypeTag`，包含 `location`、`closed`、open 链表 `next` 和 `refcount`。公开操作限定为 `msUpvalueCapture`、`msUpvalueClose`、`msUpvalueRef`、`msUpvalueUnref`、`msUpvalueFixStack`。

`MsCoroutine` 增加 `openUpvalues` 表头。`MsProto` 增加 `upvalueDescs` 与 `upvalueCount`；每个 `MsUpvalueDesc` 以 `inStack` 区分直接捕获外层局部槽与转发外层函数已有 upvalue，以 `index` 记录对应下标。Proto builder 负责描述符数组的分配、缩容和失败清理，`msProtoFree` 负责最终释放。

`MsFunction` 继续使用现有 upvalue 指针数组字段，新增 `msFunctionAttachUpvalues` 移交装配数组所有权。`msFunctionReleaseStorage` 逐槽 unref 并释放数组。`msCloseState` 保持先销毁协程、再销毁 heap 对象的顺序，确保最后一个 upvalue 引用释放时节点已经关闭。

## 编译器解析与关闭点

`MsFuncCtx` 增加按首次引用顺序排列的 upvalue 元数据。名字解析先查当前函数局部和显式 `global`，再从直接外层逐层向外解析：

1. 在直接外层找到局部时，标记该局部 `isCaptured`，在当前函数添加或复用 `inStack=1` 描述符。
2. 在更外层找到局部时，中间函数必须已经拥有或新增指向同一变量的 `inStack=0` 描述符，当前函数再转发该描述符。
3. 当前函数内对同一变量的重复引用复用同一个 upvalue 下标；局部遮蔽和 `global` 声明保持原有优先级。
4. 读写分别发射 `LOAD_UPVAL` 与 `STORE_UPVAL`，复合赋值和自增自修复用同一路径。删除任务 13 的 E310 占位拒绝。

每个词法块可根据退出时移除的局部条目的 `isCaptured` 判断是否发射 `CLOSE_UPVALS`，操作数为本块最低捕获槽位。普通块退出在局部槽失效前发射；`break` 与 `continue` 根据 loop context 记录的目标 scope depth，只为跳转实际退出的块补发关闭指令。函数最外层和参数由 `RETURN`、`TAIL_CALL` 的隐式关闭统一兜底，无捕获块不增加指令。

子 Proto 构建成功后，其描述符数组随 Proto 进入外层常量池。`MAKE_FUNCTION` 与 `MAKE_LAMBDA` 只从求值栈弹出默认值，upvalue 装配完全由子 Proto 描述符驱动。

## VM 执行与生命周期

`LOAD_UPVAL` 和 `STORE_UPVAL` 通过当前帧借用的 upvalue 数组间接读写 `location`，不区分 open 与 closed。`CLOSE_UPVALS A` 关闭当前帧槽位大于等于 A 的全部 open 节点。

MAKE 指令先按任务 13 复制默认值并创建函数对象，再为每个描述符分配一个引用：`inStack=1` 调用 `msUpvalueCapture`，`inStack=0` 对父帧对应 upvalue 调用 `msUpvalueRef`。描述符、索引和数组长度必须校验；任一分配失败时按逆序释放已取得的引用、装配数组和 defaults，并保留统一 OOM 传播。

所有帧退出路径都必须关闭本帧 open upvalue：

- 普通 `RETURN` 和 C 函数尾返回在拆除帧前关闭。
- MS 函数 `TAIL_CALL` 在参数绑定和必要栈扩容之后、覆盖当前局部窗口之前关闭。
- `msVmRun` 出错时从当前帧向 `stopAt` 逐帧关闭，再恢复帧数和栈顶。
- `msCoroutineDestroy` 在释放求值栈前逐帧关闭全部存活帧。

`msVmEnsureStack` 成功扩容后调用 `msUpvalueFixStack`，按新旧栈地址差修复全部 open 节点。closed 节点已经摘链，不参与重定位。压帧和尾调用继续复制函数对象的 upvalue 数组及计数到帧的借用字段。

## 错误处理与内存纪律

所有堆存储只经 `msAlloc`、`msRealloc`、`msFree` 管理。open 链表不拥有节点，函数对象的每个 upvalue 槽位持有一个引用；捕获或转发失败必须平衡引用计数。`msUpvalueUnref` 在归零时断言节点已关闭并释放结构体。

编译错误保留现有诊断与 sticky error 机制；VM 的非法描述符、越界下标和栈形状错误沿用带源码位置的运行时错误。任务 17 之前不触发 GC；后续 GC 只需标记函数及帧 upvalue 指向的值，节点本体仍由引用计数释放。

## 文档同步

实现时同步任务 05 的 Proto 元数据和 MAKE 指令说明、任务 13 的函数字段名与默认值栈布局，移除“upvalue 经求值栈传递”的旧预留描述。任务 14 的验收项只在实际验证通过后勾选，并同步任务索引状态。

## 测试与验收

按任务 14 清单新增 `tests/ms/closures/` 脚本，使用内建 `assert` 与 `print`，不使用 list/dict 字面量保存闭包。覆盖：

- 读写捕获、计数器独立性、getter/setter 共享、普通返回与尾返回后的逃逸；
- 循环变量单一绑定、块局部逐迭代独立、块退出及 `break`/`continue` 关闭；
- 三层嵌套转发、lambda、局部遮蔽与 `global`、求值栈扩容后的指针修复；
- 存活闭包存在时运行时错误的帧清理路径，并检查预期退出码和错误文本。

移除 `tests/ms/functions/err_outer_local.ms` 及同伴文件，把场景转为 `write_capture.ms` 正例。采用脚本先行的小步 TDD，每组脚本先确认因缺少对应能力而失败，再实现最小代码使其通过。

最终在独立 worktree 内运行 Windows MSVC Debug 与 Release 构建、完整 CTest、直接 `python run_tests.py`、格式差异检查和根产物检查，并核对关闭状态后的分配统计。当前环境不声称 Linux、macOS 或 ASAN 验证。全部验证通过后才提交实现并合并回 `main`，合并后在 `main` 再执行完整回归。
