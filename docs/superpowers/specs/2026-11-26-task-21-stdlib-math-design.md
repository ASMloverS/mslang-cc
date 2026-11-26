# 任务 21：标准库 math 设计

## 背景与目标

任务 21 以 `docs/tasks/21-stdlib-math.md` 为需求基线，交付 `math` 的 4 个常量与 23 个函数。实现严格保持 int/float 参数约定、取整与绝对值的返回类型、定义域错误分类，以及 int64 整数结果的安全边界。

任务 18 已提供模块注册、对象构造、属性写入和错误 API，任务 19/20 已建立启动注册链。当前 `main` 的 Windows MSVC Debug 基线为 18/18 CTests、199/199 脚本通过。

任务 19 已明确：完整 import 属于任务 24，v0.1 的 fmt、strings、math 先以同名全局变量暴露。因此本任务注册后预绑定全局 `math`，不提前实现编译器/VM import；任务 21 文档中的相关旧表述随完成记录同步澄清。

## 方案选择

1. 采用独立 C 薄封装：共享参数提取、整数幅度和注册辅助，各函数显式表达自己的定义域与返回类型。代码直接对应规范，便于逐项审查和测试。
2. 用统一回调表和通用分派覆盖全部函数：可减少包装函数数量，但可选 base、类型保持、谓词和整数函数使分派规则复杂，不采用。
3. 将数学函数加入 VM 内建命名空间：绕过已有模块注册机制，无法交付 `math` 模块对象，不采用。

## 模块结构与注册

新增 `stdlib/ms_std_math.h` 与 `stdlib/ms_std_math.c`。头文件包含 `<mslang/mslang.h>`，只声明 `MsResult msStdMathRegister(MsState* L)`；实现文件内的常量表、23 项方法表、模块定义和全部辅助函数均为 `static`。

`msStdMathRegister` 先经 `msRegisterModule` 注册函数，再用 `msModuleFind` 取得模块。常量 `pi`/`e` 使用显式双精度字面量，`inf`/`nan` 使用 C11 `INFINITY`/`NAN`。每个常量由 `msNewFloat` 创建后立即经模块内部注册辅助 `msModuleSetAttr` 写入；公共 `msSetAttr` 继续拒绝脚本修改只读模块。注册期间保存并恢复根深度，任何分配或属性写入失败都恢复根并返回状态错误。最后沿用 fmt/strings 的模式把模块预绑定到全局 `math`。

`stdlib/ms_stdlib.c` 将 math 接到 fmt、strings 之后，`CMakeLists.txt` 把新实现加入静态库、共享库及内部测试库共用的 `MSLANG_SOURCES`。

## 参数与数值语义

`mathArgAsDouble` 只接受 int/float，int 显式转换为 double；`mathArgAsInt64` 只接受 int。bool、nil、str 及其他类型均报 TypeError。所有包装函数先检查 argc，再提取参数；`log` 只接受一至两个参数，缺省 base 为自然对数。

`floor`/`ceil`/`trunc` 对 int 原样返回值，对 float 返回对应 C11 运算的 float；`abs` 同样保持类型。`sqrt`、`pow`、`exp`、对数和三角函数返回 float，三个谓词返回 bool。浮点测试统一使用绝对 epsilon，不依赖精确位比较。

`gcd`/`lcm`/`factorial` 只接受 int。`gcd` 在非负 uint64 幅度上执行 Euclid 算法，`lcm` 先除后乘并检查结果上限，`factorial` 接受 0 至 20。`INT64_MIN` 的幅度计算使用无符号转换，避免有符号取负和乘法溢出。

## 错误与边界

定义域错误在调用 C 数学库之前显式检查并抛 ValueError，包括负平方根、非正对数真数、非法 base、asin/acos 越界、零的负次幂、负底数的非整数次幂及负阶乘。`abs`、`gcd`、`lcm`、`factorial` 的 int64 结果不可表示时也按任务契约抛 ValueError。

实现不读取 `errno`。实数域有定义但超出双精度范围的结果保留 IEEE 754 行为，例如 `exp(1000.0)` 返回 `inf`。`pow(0, 0)`、`atan2(0, 0)`、NaN 与无穷谓词均按任务文档和 C11 语义处理。模块自身不分配额外堆内存，结果对象由解释器状态持有。

## 测试与验收

严格采用 TDD：先在 `tests/ms/stdlib/math/` 添加完整脚本并确认因 `math` 未定义而失败，再按功能组实现。正向用例覆盖模块元数据、全部常量与函数、int/float 类型保持、特殊值、整数边界和 GC 压力；每个类型、定义域和溢出首失败点使用独立脚本，并以 `.exit`/`.err` 断言退出码与 TypeError/ValueError 类别。

完成后运行 Windows MSVC Debug、Release 和 shared Debug 的配置、构建、CTest、完整脚本驱动、头文件自包含、构建产物及 `git diff --check` 检查。本机不宣称 Linux、macOS 或 ASAN 已验证。审查完整 diff 并修复范围内问题后合并 `main`，在 `main` 复测，再删除任务分支和 Worktree。
