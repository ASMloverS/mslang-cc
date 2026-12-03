# 任务 30：切片与下标完善设计

## 背景与目标

任务 30 以 `docs/tasks/30-slicing.md` 为已批准的需求基线，交付 list 与 str 的 Python 风格切片、list 切片赋值与删除，以及统一的下标边界行为。parser 已产出三分量可空的 `MS_AST_SLICE`，本任务补齐编译器、对象操作与 VM 执行链路；bytes、tuple、set 和实例切片协议不在本任务范围内。

未修改基线 `8c0fae2` 已通过 21/21 CTests 与 380/380 个 MS 脚本。实现使用 `.worktrees/task-30-slicing` 和 `task-30-slicing` 分支，完成后以非快进提交合并回 `main`，复测并删除开发分支与 worktree，不推送远端。

## 方案选择

1. 新增共享 `ms_slice` 归一化与序列操作模块，追加 `MS_OP_SET_SLICE`、`MS_OP_DEL_SLICE`，复用现有编译器和 VM 分派，采用。边界语义集中，任务 32 可直接复用，改动与既有架构一致。
2. 在 VM 的 list/str 分支分别实现归一化和复制算法，不采用。正负步长和缺省分量逻辑会重复，后续序列类型容易产生不一致。
3. 把切片脱糖为隐藏内建或序列方法调用，不采用。该方案偏离既定 `MS_OP_SLICE` 指令契约，引入名字查找和调用开销，也不能自然表达切片删除。

## 当前实现适配

AST 字段确认为 `target/start/stop/step`。编译器现有 `msCompilerCompileExpr`、单目标下标赋值、`msCompilerCompileDel` 和 `msCompilerEmitABC` 可直接扩展；parser 的 `astIsAssignableTarget` 需要接纳普通赋值和删除中的切片，复合赋值仍由编译器拒绝。

对象层已有 `struct MsList`、`msListNormalizeIndex`、`msListAppendValue`，以及 `msUtf8RuneCount`、`msUtf8DecodeRune`。在 `ms_list` 中提取内部 `msListReserve`，让追加与连续切片伸缩共用容量管理；在 `ms_str_op` 增加码点序号到字节偏移的扫描原语，供字符串单下标和切片共用。现有 `msVmStringGet` 保留在 VM 中并改为调用该原语，错误文本与脚本异常类型保持不变。

切片赋值右值通过实际接口 `msIterGetIter`/`msIterNext` 收集。临时 list、迭代器及每次迭代值按 `msVmRootPush`/`msVmRootPop` 的既有模式入根；目标、右值和三个分量在 VM 求值栈上保持可达。`msRaiseTypeError`/`msRaiseValueError` 与既存 IndexError 前缀路径经 VM 边界转换为真实异常对象，脚本捕获类型和既有 stderr 文本均保持兼容。

## 切片归一化与序列操作

新增 `src/object/ms_slice.{c,h}` 和 `struct MsSliceRange`，公开内部接口 `msSliceUnpack`、`msListSlice`、`msListSetSlice`、`msListDelSlice`、`msStrSlice`。`msSliceUnpack` 是唯一切片边界权威：nil 表示缺省，非 int 分量抛 TypeError，零步长抛 ValueError；正步长把边界钳制到 `[0, len]`，负步长使用 `[-1, len - 1]` 和缺省 stop 的 `-1` 哨兵，并计算精确结果长度。所有差值和长度公式先保证方向，再避免有符号整数溢出。

list 读取始终生成新 list，元素保持浅拷贝；空结果也生成新对象。连续赋值先按新旧段长差扩容或移动尾部，再写入已收集元素；扩展切片要求长度严格相等。连续删除用 `memmove`，扩展删除按选中下标单遍压实，所有删除只减少逻辑长度并清空尾部槽，不释放元素对象或缩减容量。

str 以 Unicode 码点为索引单位。全串覆盖返回原对象；连续切片只复制起止字节区间；带步长切片先收集选中码点的字节区间和总字节数，再构造新字符串。空串、多字节字符、负步长及所有越界钳制与 Python 对齐。list/str 单下标继续支持负索引，越界抛 IndexError；任何切片越界都不抛 IndexError。

## 指令与编译数据流

`MS_OP_SLICE` 使用 ABC 无操作数编码，栈形为 `target start stop step`，缺省分量由编译器压 nil，执行后替换为一个结果。`MS_OP_SET_SLICE` 与 `MS_OP_DEL_SLICE` 紧跟 `MS_OP_SLICE` 加入枚举和元数据表；栈形分别为 `value target start stop step` 和 `target start stop step`。赋值按任务约定先求右值，再求目标及分量；删除只求目标及分量。三条指令分别产生 `-3`、`-5`、`-4` 的编译期栈深变化。

VM 对 list/str 调用共享对象接口；dict、实例、range 和其他类型读取切片时抛 `TypeError("not subscriptable with slice")`。赋值与删除仅接受 list，str 等不可变或不支持类型抛 TypeError。每条路径先校验求值栈深度，分配或脚本迭代后刷新帧指针，失败时保持统一异常展开语义。

普通单目标赋值接纳 `MS_AST_SLICE` 并要求恰好一个右值；`del` 复用同一分量发射辅助函数。多目标、声明和解包不扩展为切片目标；`xs[i:j] += ys` 等复合赋值继续使用既有非法目标诊断。表达式求值顺序、嵌套后缀链和复杂分量各只求值一次。

当前任务 29 后共有 80 条指令，新增两条后为 82 条。字节码无持久化兼容负担，允许容器组内重编号；同步更新任务 05 的枚举、操作数约定与计数、任务 08 的指令清单和软预算说明，以及 opcode C 测试。

## 测试与验收

采用 TDD：先在 worktree 添加 `tests/ms/slicing/` 的 `list_basic.ms`、`list_negative_step.ms`、`str_slice.ms`、`slice_assign.ms`、`slice_assign_step.ms`、`errors.ms`、`compile_forms.ms`，确认因缺少编译支持而失败；随后在 opcode、compiler 和 VM 的既有 C 测试中先添加会失败的元数据、栈形、异常类型和运行时断言，再实现对应功能。另补 GC 压力、自赋值、任意可迭代右值、扩展切片长度不符和复杂求值顺序覆盖。

每个正向脚本使用内建 `assert` 并以辨识度高的 `print` 收尾；负向行为优先用具体 `except` 类型断言，编译负例使用既有 `.exit`/`.err` 同伴机制。逐阶段运行聚焦脚本和相关 CTests，最后执行 Windows MSVC static Debug、static Release、shared Debug 的构建、完整 CTest 与 `run_tests.py`，并检查头文件自包含、UTF-8/LF、行宽、尾随空白、构建产物和 `git diff --check`。

只勾选实际验证的验收项；Linux、macOS 与本机不可用的 sanitizer 明确记录为未验证。完整 diff 审查发现的范围内缺陷先增加红灯回归再修复，验证完成后更新任务状态和实施记录，再合并与清理。
