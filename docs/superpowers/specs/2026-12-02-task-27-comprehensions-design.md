# 任务 27：推导式设计

## 背景与目标

任务 27 以 `docs/tasks/27-comprehensions.md` 为权威契约，在任务 26 已完成的迭代协议、解包、作用域和闭包机制上交付 list、dict、set 三种推导式的编译管线。list/dict 推导式须在脚本中完整可用；set 类型本体属于任务 32，本任务只保证 set 推导式生成完整字节码，并由 VM 抛出明确的过渡错误。

范围包括多重 `for`、各级 `if` 过滤、多目标解包、任意表达式位置嵌套、循环变量不外泄及逐轮闭包绑定。不实现生成器表达式、set 对象、新语法或独立优化 pass。

## 方案选择

1. 在当前 proto 内就地展开循环，复用既有局部变量、跳转、迭代和 upvalue 机制，采用。
2. 为每条推导式生成隐式函数 proto，再创建并调用函数对象。隔离性接近 Python，但会引入额外的 proto、调用帧及跨 proto 捕获，不符合任务契约，不采用。
3. 在 parser 中把推导式改写成普通 AST 循环。会丢失表达式求值位置并需要合成语句树，且任务明确限定只扩展编译器与 VM，不采用。

## 当前实现适配

`MS_AST_LIST_COMP`、`MS_AST_DICT_COMP`、`MS_AST_SET_COMP` 已存在。实际 AST 的 `clauses` 是 `MS_AST_FOR` 与 `MS_AST_IF` 的顺序列表，而不是任务文档早期假定的“每个 for 节点内挂一个 cond”。编译器按顺序消费子句：`FOR` 开启一级递归循环，随后的 `IF` 向当前级回边发射条件跳转，遇到下一 `FOR` 时递归进入下一级，末尾发射元素。

任务 26 已定稿 `GET_ITER`、 `ITER_NEXT`、`UNPACK`、`POP` 的真实栈约定，可直接复用。推导式只包含表达式，不能含 `break`/`continue` 语句，因此不注册合成 `MsLoopContext`，外层循环上下文保持不动。

`APPEND` 已按 A = 弹出元素后目标 list 距栈顶的槽位深度实现。新增 `DICT_ADD` 与 `SET_ADD`，连同元数据一起追加到 opcode 枚举末尾，避免改变既有指令编号。当前指令数恰为 80，为满足任务契约的 80 条目标上限，先沿用任务 26 对未实现 select 占位的处理，移除 5 个没有任何 VM 实现的 v0.3 并发占位指令；最终指令数为 77，既有已实现指令编号不变，未来并发任务随实现重新登记所需指令。

## 编译模板与栈不变量

最外层 iterable 在进入隐式作用域前求值并执行 `GET_ITER`，随后压入一个推导式块作用域并构建空结果容器。每个后续 `FOR` 在当前外层迭代中求值 iterable、取迭代器、声明目标并生成循环头。单目标直接 `STORE_LOCAL`，多目标先 `UNPACK`，再逆序存储。

结果容器位于第一个迭代器之上、后续迭代器之下。内层第 n 级发射元素时，结果上方有 n-1 个活跃迭代器，因此 list/set 的 A 为 n，dict 也使用同一定位口径。dict 先求值 key、再求值 value，`DICT_ADD` 弹 value/key 后按 A 找到结果 dict。

每个 `IF` 编译条件并用 `JUMP_IF_FALSE` 跳到当前级回边前的汇合点。最内层无后续子句时求值元素并发射 `APPEND`、`DICT_ADD` 或 `SET_ADD`。正常耗尽由 `ITER_NEXT` 弹出本级迭代器；编译器在修补耗尽跳转时恢复对应静态栈深，最终只留下结果容器，并更新 `stackMax`。

## 作用域与逐轮捕获

整条推导式的所有级联目标共享一个隐式块作用域，声明顺序即解析顺序，同名后声明目标自然遮蔽先声明目标。嵌套推导式另压自己的作用域。作用域结束后局部名不可解析，模块顶层和函数内使用同一路径。

每级记录自己的目标槽位起点。回边前从该级槽位范围内查找最低的被捕获槽位并发射 `CLOSE_UPVALS`，不能直接使用整个共享作用域的首个捕获槽位，否则内层回边会过早关闭外层目标。外层回边可以关闭其后的所有捕获槽位；已随内层回边关闭的 upvalue 不会被重复关闭。`if` 为假与正常元素路径都汇合到该关闭点。

## VM 容器指令与错误

`DICT_ADD` 校验目标深度与栈下溢，要求目标为 dict，调用 `msDictSetValue` 继承可哈希检查、重复键原位覆盖和插入序语义。目标、key、value 在调用期间均由求值栈持有；可能触发脚本哈希或分配后刷新 frame，并只在成功时弹出 key/value。

`BUILD_SET` 与 `SET_ADD` 在本任务统一抛出 `RuntimeError: set type not implemented (task 32)`。编译器仍生成两者的完整指令流，不提前拒绝 set AST；任务 32 只需替换这两个 VM 分支。list/dict 的不可迭代、解包长度、不可哈希键、元素表达式异常和 OOM 均沿用现有异常展开路径，不新增诊断体系。

## 测试与验收

先建立未修改代码的 Debug 基线，再按 list 基础/过滤、级联/解包、dict、嵌套/作用域/闭包、set 占位分组添加失败测试。实现 `docs/tasks/27-comprehensions.md` 列出的全部 `tests/ms/comprehensions/` 脚本及负例；低层 opcode 元数据、编译指令顺序、操作数深度、栈深与 VM 错误补入既有 C 测试。

最终在 Worktree 内执行 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整 `run_tests.py`，另做头文件自包含、格式、行宽、构建产物和 `git diff --check` 检查。只有实际执行的验收项标记完成，Linux、macOS 与不可用的 sanitizer 明确记录为未验证。全绿后更新任务状态和验证记录，再合并 `main`，删除开发分支并移除任务 Worktree。
