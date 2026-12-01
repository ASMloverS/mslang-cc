# 任务 26：for-in 迭代协议设计

## 背景与目标

任务 26 以 `docs/tasks/26-iteration-protocol.md` 为权威契约，在现有对象模型、class 魔术方法、异常、容器、闭包、编译器和 VM 上交付统一迭代协议。脚本将支持 `for x in xs`、多目标解包、自定义 `__iter__`/`__next__`、惰性 `range`、`iter`/`next` 以及 `enumerate`/`zip`/`map`/`filter`/`sorted`/`reversed`。

本任务不实现 bytes/tuple/set 迭代、推导式、切片、for-else、双参哨兵 `iter` 或并发 channel。任务 11 已上提的星号解包操作数 `Bx` 必须保留，不能把通用协议实现退回成仅支持精确长度解包。

## 方案选择

1. 扩展现有对象模型、VM 和编译器，以 `msIterGetIter`/`msIterNext` 统一原生容器、惰性内建和脚本实例协议，采用。
2. 为 list/dict/str/range 分别生成专用字节码和循环模板。原生热路径较直接，但会复制控制流、异常和解包逻辑，也无法统一自定义实例及后续内建，不采用。
3. 仅用脚本 class 和内建回调模拟迭代。无需新增原生对象，但无法避免耗尽异常开销，也不满足 `MS_TYPE_RANGE`、原生游标和既有指令契约，不采用。

## 当前实现适配

当前类型枚举名是 `MsObjTag`，不是任务文档早期假定的 `MsTypeTag`；在 `MS_TYPE_C_TYPE` 后追加 `MS_TYPE_RANGE`，静态断言和名称表同步改为 21 项。对象分配统一走 `msObjectAlloc`，跨分配局部引用使用现有 `msVmRootPush`/`msVmRootPop`，GC 子对象挂接位于 `msObjTraverse`，对象大小位于 `msObjSize`。

脚本协议使用现有 `msMagicFind`/`msMagicCall`，函数回调使用 `msVmCallObject`。`__iter__` 和 `__next__` 已在魔术名表中，无需新增名称缓存。异常通过 `msRaise*`/`msVmRaiseFmt` 体系抛出；慢路径只清除 `__next__` 边界处的 `StopIteration`，其他异常原样传播。

`MS_OP_GET_ITER`、`MS_OP_ITER_NEXT`、`MS_OP_UNPACK` 已编码但前两者尚未分派；`UNPACK` 当前仅支持 list。新增 `MS_OP_POP` 到既有迭代指令之后，保持已登记指令编号稳定，并补元数据与 C 测试。`ITER_NEXT` 使用 sAx，耗尽时弹迭代器并跳转，成功时压值继续。

## 迭代器与 range 对象

新增自包含的 `src/object/ms_iterator.h` 和实现文件，定义 `MsIterKind`、`struct MsIterator`、`struct MsRange` 以及协议入口。原生迭代器使用单一结构体加 kind 分派，持有 `source`/`aux`、游标和 range 状态；脚本实例自身作为迭代器，不强制包装成 `MsIterator`。

`msIterGetIter` 的顺序为：已有原生迭代器返回自身；list/dict/str/range 创建新迭代器；实例调用零参 `__iter__` 并校验返回值具有原生或实例 `__next__`；其他值抛 `TypeError`。原生迭代器的显式 `__next__` 属性与 `next()` 共用同一原生分派，耗尽时仅在脚本可见边界物化 `StopIteration`。

`msIterNext` 采用三态约定：`MS_OK + hasValue=true` 产出值，`MS_OK + hasValue=false` 干净耗尽，非 OK 传播错误。list 按下标游标并允许看到追加元素；dict 按 `msDictNext` 插入序产出二元素 list；str 按 UTF-8 码点产出单字符 str；range 每次创建独立游标。复合迭代器递归消费内层协议，zip 最短截断，map/filter 保持惰性。

`MsRange` 只保存 start/stop/step，不物化元素。构造保留任务 10 的参数校验；元素数使用无符号差值计算，超过 `INT64_MAX` 时抛 `ValueError`，与现有实现的可表示长度限制一致。`len`、正负整数下标和重复迭代共用同一长度公式；写入或删除下标抛 `TypeError`。迭代推进必须避免有符号溢出：产出最后一个元素后不再执行可能越界的 `current += step`。

## 复合内建与排序

`iter` 只接受一个参数；`next` 接受一或两个参数，默认值只在已经耗尽时返回，不预先消费额外元素。`enumerate` 校验 start 为 int；`map`/`filter` 校验可调用性，filter 允许 nil 谓词；`reversed` 仅接受 list/str/range。

任务契约对 `zip` 的“至少一个参数”和测试清单的“空参数迭代得空”存在冲突。本设计采用测试清单及 Python 语义：`zip()` 合法并立即耗尽，其余参数均在构造时转换为迭代器，部分构造失败时传播原错误。

`sorted` 先通过协议收集新 list，key 非 nil 时装饰为键/原值对，使用 C 侧稳定归并排序，reverse 只反转比较方向而不反置相等元素；原输入不被修改。原生比较复用 `msObjectCompare`，不支持的组合抛 `TypeError`。key 调用、临时数组和排序中的对象引用全部纳入根纪律，失败路径释放辅助存储并保留异常。

## for-in、解包与控制流

编译器先在隐式目标作用域之外求值 iterable，再发 `GET_ITER`。目标变量声明在整条 for-in 的隐式块中，循环后不可见；外层同名变量不受影响。每轮由 `ITER_NEXT` 取值，单目标直接存储，多目标经通用 `UNPACK` 后逆序存储。目标被闭包捕获时，在回边及相应控制流出口关闭该轮 upvalue，保证逐轮绑定。

`continue` 汇合到逐轮关闭与回边；`break` 经 `MS_OP_POP 1` 清理仍在求值栈上的迭代器后，与正常耗尽出口汇合。现有 `MsLoopContext`、finally 控制流副本和 `msCompilerPopScope` 继续复用，必要时仅扩展循环上下文记录 for-in 的栈清理形态，不另建控制流机制。

`UNPACK` 泛化为任意可迭代对象，同时保留 `Bx == MS_UNPACK_NO_STAR` 的精确长度语义和星号目标的最少长度/余项 list 语义。已产出值立即压入求值栈作为 GC 根；长度错误和回调异常经现有 VM 错误展开路径传播。

## StopIteration 边界

原生耗尽不创建异常。实例 `__next__` 正常返回即产出值；其抛出的 `StopIteration` 在 `msIterNext` 内识别、清除并转换成干净耗尽；其他异常不吞掉。循环体、key/map/filter 回调或其他脚本代码显式抛出的 `StopIteration` 不经过实例 `__next__` 的该出口时照常传播，不能被 for 静默终止。

显式 `next(it)` 将干净耗尽转换成 `StopIteration`，`next(it, default)` 则返回 default。`for` 和后续推导式只消费三态接口的干净耗尽结果。

## 内存、测试与验收

`MsIterator.source` 和 `aux` 在 `msObjTraverse` 中标记，`MsIterator`/`MsRange` 在 `msObjSize` 中返回准确大小。dict 对、enumerate/zip 项、字符串字符、复合迭代器内层值及排序临时值在跨分配或脚本调用前入根；所有失败路径恢复根栈深度。

先建立未修改代码的 Debug 基线，再按原生协议、for-in/解包、自定义实例、range、复合内建和 GC 压力分组添加失败测试。实现 `docs/tasks/26-iteration-protocol.md` 列出的全部 `tests/ms/iteration/` 脚本，并更新 `tests/ms/builtin/range.ms`；低层 opcode、对象布局、通用解包和 GC 不变量补入既有 C 测试。

最终在 Worktree 内执行 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整 `run_tests.py`，另做头文件自包含、格式、行宽、构建产物和 `git diff --check` 检查。只有实际执行的验收项标记完成，Linux、macOS 与不可用的 sanitizer 明确记录为未验证。全绿后更新任务状态和验证记录，再合并 `main`，删除开发分支并移除任务 Worktree。
