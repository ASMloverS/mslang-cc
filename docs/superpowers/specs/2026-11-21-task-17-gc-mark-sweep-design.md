# 任务 17：GC 标记-清除设计

## 背景与目标

任务 17 以 `docs/tasks/17-gc-mark-sweep.md` 为需求基线，交付单线程 STW 黑白标记-清除收集器。所有普通堆对象统一登记，根可达对象跨收集存活，不可达对象（包括循环引用）被释放；初始阈值为 1 MiB，收集后按存活量自适应。公开 C API、并发 safepoint、写屏障、增量三色标记与终结器不在本任务范围。

## 方案选择

1. 全面改写对象构造函数，让所有构造入口显式接收 `MsState`。所有权直接，但会扩大对象、字符串、编译器和测试的签名改动。
2. 把 GC 状态继续留在 `MsHeap`。改动最小，却偏离任务 17 的模块边界，也不利于任务 47 按线程拆分根栈。
3. 采用本设计：`MsState` 内嵌 `struct MsGc`，GC 接管全对象链表、显式根栈和收集统计；`MsHeap` 保留内建类型、单例与驻留表，并记录所属 `MsState`。现有 `msObjectAlloc(heap, ...)` 构造入口经该指针接入 `msGcAlloc`，集中修改所有权而不扩散签名变化。

## GC 状态与对象所有权

新增 `src/gc/ms_gc.h` 和 `src/gc/ms_gc.c`，提供任务 17 约定的 `MsGcColor`、`MsGcStats`、`MsGc` 与内部接口。`MS_GC_WHITE`/`MS_GC_BLACK` 替代现有 `MS_MARK_WHITE`/`MS_MARK_BLACK`。普通对象进入 `gc->allObjects`，静态内嵌的类型、nil/bool 单例和小整数缓存保持黑色且不进入链表。

`msHeapInit` 接收所属状态并保存反向指针。`msObjectAlloc` 只负责原始内存和类型头初始化，然后调用 `msGcAlloc`；后者在入链前按阈值尝试完整收集，成功后以白色入链并登记对象数和字节数。收集失败时对象模块释放尚未入链的原始内存并传播 OOM。

对象模块提供 `msObjTraverse`、`msObjFree`、`msObjSize`。清除路径先摘链再调用 `msObjFree`，避免原 `msObjectFree` 的二次查找；既有显式释放入口保留为“查找摘链 + `msObjFree`”包装。`msGcFreeAllObjects` 线性释放链表，`msHeapDestroy` 只再处理驻留桶等堆模块资源，`msGcDestroy` 释放标记栈和根栈数组。

## 标记、遍历与根集

`msGcMarkObject` 对 NULL 和黑色对象为无操作；白色对象在标记栈扩容成功后染黑并入栈，失败则保持白色并返回 OOM。每轮完整收集开始时复位普通对象颜色和标记栈，确保前一次 OOM 的部分标记不会影响后续重试。`msGcMarkStep` 每轮最多遍历预算数量的对象，不使用递归；`msGcCollect` 循环驱动它直到栈空，随后清除并更新统计。

分类型遍历规则如下：

- list 标记所有存活元素；dict 标记非墓碑条目的键和值。
- class 标记名称、方法和静态成员表；instance 标记类与属性表；bound method 标记接收者和可调用对象。
- function 标记 Proto、默认值和 upvalue 当前值；C function 标记名称。
- 标量、字符串及未实现标签没有子对象。

`Proto` 不进入 GC 链表，也不由清除阶段释放，而由父常量池、函数对象和活动求值通过 `refcount` 共享；`msProtoFree` 释放一个引用，最后引用才释放本体。标记 Proto 时把其名称、源文件、参数名和常量池子对象送入标记栈，子 Proto 同样作为工作项。GC 与 Proto 各记录标记纪元，同一轮重复引用只入栈一次，跨轮次无需递归重置 Proto 树。

根扫描覆盖主协程、全局键值、内建类型、显式根栈、错误槽、`__init__` 名称、list/dict 方法缓存、驻留字符串与静态单例/整数缓存。协程扫描包括每帧 Proto、upvalue 当前值和求值栈有效区间。参数绑定使用的 scratch 数组增加有效长度并纳入扫描，避免绑定期间分配误收参数。

现有 `msVmRootPush`/`msVmRootPop` 改为 `msGcRootPush`/`msGcRootPop` 薄包装，不再借用求值栈。根栈严格 LIFO、允许 NULL 占位，扩容失败传播 OOM 并恢复调用前根数。

## 触发、统计与错误

`allocBytes` 在对象登记时累加；list/dict 自有缓冲区的新增容量通过 `msGcAccountAlloc` 登记，但不主动触发。`lastLiveBytes` 按存活对象的 `msObjSize` 计算，阈值更新为 `max(1 MiB, lastLiveBytes * 2)`，并处理乘法溢出。`objectCount`、`collectCount` 和阈值可通过 `msGcGetStats` 快照读取。

嵌套禁用只抑制自动触发，手动 `msGcCollect` 始终执行。重新启用计数归零且已越阈时补做一次收集；OOM 经状态错误槽传播。清除不分配、不失败，GC 不移动对象，也不调用脚本终结器。

编译器常量当前只存在手动 Proto 图中，尚未进入 VM 根集。编译阶段暂时嵌套禁用自动 GC；编译产物先作为 Proto 遍历入口压入显式根栈，再恢复 GC。执行结束后先弹出临时根，再按现有所有权释放 Proto。运行阶段不做全局禁用，分配压力测试可真实触发收集。

## 测试与验收

采用 C 单元测试和 ms 脚本测试先行的 TDD。`tests/c/test_gc.c` 覆盖初始化、登记、幂等标记、预算步进、各类根、循环垃圾、存活内容、阈值自适应、嵌套禁用、根栈增长/NULL/LIFO、OOM 重试和关闭归零；既有对象/编译器/VM 测试同步适配链表与根栈所有权。

`tests/ms/gc/` 新增分配压力、存活集、循环引用、递归调用帧和大 range 五个脚本及预期输出，确保累计分配远超 1 MiB 后结果仍正确。最终运行完整脚本驱动、CTest、Windows MSVC Debug/Release 和构建产物检查；本机不声称 Linux、macOS 或 ASAN 已验证。全部通过后合并 `main`，在 `main` 复测，再删除任务分支与 Worktree。
