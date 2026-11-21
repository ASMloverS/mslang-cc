# 任务 16：list 与 dict 容器设计

## 背景与目标

任务 16 以 `docs/tasks/16-containers-list-dict.md` 为需求基线，在现有字面量、动态数组和插入序线性表之上交付完整 list/dict 语义。范围包括公开 C API、下标读写与删除、成员测试、递归按值相等、容器方法和常规插入保序的哈希 dict（删除后墓碑复用为明确例外）；切片、tuple/set/bytes 与 for-in 迭代不在本次范围。

## 方案选择

1. 保留线性 dict 最简单，但无法满足本任务的哈希查找与压实存储目标。
2. 链表分桶可保持插入序，却增加节点分配和另一条顺序链，内存与释放路径更复杂。
3. 采用任务规定的稠密条目数组加稀疏索引数组。稠密数组承担常规插入/覆盖保序和按当前槽位顺序遍历，稀疏数组承担开放定址查找；扩容时一次性压实并重建索引，保持存活条目的当前相对顺序。这是本设计的实现方案。

list 沿用现有动态数组，首次容量为 4，此后倍增，不主动缩容。所有缓冲区继续经现有分配器管理。

## 存储与核心操作

`MsList` 保持 `items/len/capacity` 布局。模块内新增索引归一化、读取、覆盖、插入、删除、弹出、首个相等元素移除、包含和相等操作。读取与删除接受负索引，越界设置运行时错误；`insert` 按 Python 语义钳制到 `[0, len]`。

`MsDict` 改为 `entries/entriesLen/used/fill/indices/mask`。条目缓存键哈希，墓碑以空键表示；索引槽保存稠密下标加一。常规新键追加到稠密数组尾部，已存在键只替换值；插入遇墓碑则复用首个墓碑，因此删除后重插可回到原稠密槽位而非末尾。该行为是本任务明确规定的顺序例外/已知限制，不宣称与 Python 的删除后重插顺序完全一致。扩容采用新缓冲区构建成功后替换旧表，失败保留原表；`msDictNext` 跳过墓碑并按当前稠密下标遍历。

数值相等与哈希扩展到 bool/int/float 的统一契约。不可哈希值不再触发断言，而是设置 `TypeError` 风格运行时错误并由 dict 操作传播。

## 编译、VM 与 C API

编译器接通已有 `MS_AST_INDEX` 的读取、赋值、增量赋值与删除路径，保持切片诊断不变。VM 为 list/dict 实现 `INDEX/SET_INDEX/DEL_INDEX/IN/APPEND`，复用现有字面量构建和栈错误清理；list 下标要求 int，dict 下标接受可哈希键。C API 缺键读取返回 nil，VM 缺键下标读取则报错。

公开声明放入新的 `include/mslang/container.h`。为消除公开 `void msListAppend(..., MsObject*, ...)` 与现有内部 `MsResult msListAppend(..., struct MsList*, ...)` 的 C 签名冲突，内部可变操作改名为 `msListAppendValue`、`msDictSetValue` 等，公开包装负责不透明类型检查并转发。

## 方法接入

现有内建 `MsType` 只有名称，没有方法表。为避免把任务 15 的类表耦合进所有内建类型，list/dict 模块提供名称到 `MsCFunction` 的描述表，`MsState` 缓存首次创建的 C 函数对象。既有 `msObjGetAttr/msObjHasAttr/msObjLoadMethod` 增加 list/dict 分派；直接方法调用沿用栈内接收者快路径，属性提取沿用 `MsBoundMethod`。

list 提供 `append/insert/pop/remove`；dict 提供 `get/pop/keys/values/items/update`。快照方法通过 `msDictNext` 构建新 list，`items` 的每项为二元素 list。参数数量、接收者、索引和 `update` 参数类型均由方法入口校验。

## 根纪律、错误与测试

求值栈上的容器、键和值在 VM 分配期间保持为根；方法创建快照时把结果及中间条目放入主根栈。所有错误经状态错误槽返回，负例脚本验证退出码 1。对象关闭路径释放 indices、entries/items，既有分配计数测试扩展覆盖扩容、墓碑和 OOM。本任务不交付 list/dict 的 GC 子对象遍历；标记 list 元素与 dict 存活键值留待任务 17。

采用脚本与现有 C 测试先行的 TDD：每组先新增 fixture 或断言并确认因能力缺失而失败，再实现最小通路。最终在独立 Worktree 运行 Windows MSVC Debug/Release、完整脚本与 CTest、构建产物和差异检查；本机不声称 Linux、macOS 或 ASAN 验证。全部通过后合并 main、在 main 复测，再删除任务分支和 Worktree。
