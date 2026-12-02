# 任务 28：f-string 设计

## 背景与目标

任务 28 以 `docs/tasks/28-fstring.md` 为已批准的需求基线，交付 f-string 的编译、格式化和运行时拼接。实现覆盖文本转义、任意插值表达式、Python 风格格式说明、动态嵌套替换字段、嵌套 f-string、编译期与运行期错误，以及和 `fmt` 共享渲染引擎的等价性。本任务不修改既有 lexer token 流或 AST 节点种类；`MS_AST_FSTRING_EXPR` 只增加格式 token 的原始行列，供二次解析诊断使用。不实现 `!r`/`!s`/`!a`、`__format__`、分组选项或任务范围外的语法。当前编译器和 VM 均未实现切片表达式，切片属于后续任务 30；因此任意表达式验收使用既有调用、索引、条件与 lambda，本任务不顺带交付切片运行时。

## 方案选择

1. 新增独立 `ms_fstring` 编译模块，复用任务 19 的格式引擎，并追加两条 VM 指令，采用。职责与任务契约一致，格式语义只有一份实现。
2. 将全部编译逻辑直接加入 `ms_compiler.c`。所需内部适配较少，但该文件已超过 3000 行，会进一步混合职责，不采用。
3. 在 parser 中把 f-string 改写成普通调用与拼接 AST。会丢失格式原文切片、专用诊断和一次分配拼接能力，且违反既定 AST 分工，不采用。

## 当前实现适配

现有 `struct MsFormatSpec`、`msFormatSpecInit`、`msFormatValue` 已具备 fill、四种对齐、sign、alternate、zeroPad、width、precision 和全部目标类型字母；字符串精度与宽度已按码点处理，数值零填充已按符号感知路径处理。本任务新增纯函数 `msFormatParsePySpec`，不重写渲染引擎，也不改变 Go 前端行为。现有引擎缺陷只通过失败测试驱动做范围内修正。

实际 AST 与任务约定一致：`MS_AST_FSTRING` 持有 TEXT/EXPR parts，`MS_AST_FSTRING_EXPR` 持有表达式、格式原文、`fmtLen` 和 `hasFmt`。文本段使用实际接口 `msLexerUnescapeFstringText`，而不是普通字符串的 `msLexerUnescape`。

当前 `msCompilerCompileExpr`、发射、常量和诊断函数是 `ms_compiler.c` 的文件私有函数。为让独立模块生成代码，将最小编译器内部入口提升到项目内部头文件，不复制栈深或 proto 状态。所有字节码仍经同一发射函数登记行号、stackDepth 和 stackMax，所有错误仍写入同一 `MsCompiler.sticky` 与诊断列表。

parser 只公开整源解析入口，因此嵌套字段表达式复用该入口，并要求结果恰好是一条 `MS_AST_EXPR_STMT`，再取其中的表达式节点编译。子 lexer/parser 使用独立 AST arena 和同一诊断列表；初始化后把子 lexer 的起始行列设为嵌套字段在原源码中的位置，使新增诊断保持原文件坐标。该方式不修改 parser 或 AST，也不引入包装表达式造成的列偏移。

红灯验收确认既有 lexer 会优先把格式说明起始的 `:=` 识别为赋值符，并把 `{{`/`}}` 全部计入嵌套深度。为实现任务规定的 `=` 对齐和格式段字面大括号，只调整格式扫描与冒号分派，不改变 token 流或 AST。未配对嵌套左括号仍由 lexer 以 E110 拒绝；E321 由编译器对直接构造 AST 的不配对切片做防御性诊断。

## 格式说明解析与渲染

`msFormatParsePySpec` 单遍解析 `[ [ fill ] align ] [ sign ] [ "#" ] [ "0" ] [ width ] [ "." precision ] [ type ]`，不分配内存、不访问 `MsState`。fill 必须是一个合法 UTF-8 码点且后随 align；width/precision 只收十进制数字并限制到 `INT32_MAX`。空说明产生全默认值；多余字符、缺失精度数字、非法 UTF-8 fill、`,`、`_`、`n`、`c` 均通过 `errAt` 报告准确字节偏移。

无类型和 `s` 走既有 `str()` 表示协议；数值动词沿用现有 int/bool/float 矩阵。Python 的 `FORMAT_VALUE` 入口对非数值 `zeroPad` 抛 ValueError；Go 的 fmt 前端保留既有 `%08s` 兼容行为，共享引擎不变。静态说明在编译期完整校验并报告 E320；动态说明由 VM 在运行时解析，失败转换为 ValueError。实例不新增格式化委托，仍经 `__str__`、缺省 `__repr__` 的既有路径。

## f-string 编译与栈不变量

`msFstringCompile` 顺序处理每个 part。非空 TEXT 在编译期解码、创建字符串常量并发射 `LOAD_CONST`。EXPR 先照常编译表达式：无说明时压入 nil；静态说明校验后作为字符串常量压栈；含替换字段的说明递归编译为一段规格字符串。随后 `FORMAT_VALUE` 弹规格和值并压入结果字符串，静态栈净变化为 -1。

所有非空段完成后，`BUILD_STRING Bx` 弹出 Bx 个字符串并压入一个结果，静态栈净变化为 `1 - Bx`。零段时发射空字符串常量，单段时不发射 `BUILD_STRING`。段数必须适配指令的 16 位 Bx；溢出沿用编译器诊断与 sticky 错误路径，不写截断操作数。

嵌套说明扫描把 `{{`/`}}` 作为字面大括号文本，把单个 `{...}` 作为替换字段；按配对深度寻找顶层首个 `:` 分割表达式和子说明。表达式编译进当前 proto，因而沿用当前局部变量、upvalue 和全局解析。字段值经 `FORMAT_VALUE` 转成文本，各字面段与字段段由 `BUILD_STRING` 拼成已解析规格，再交给外层 `FORMAT_VALUE`。括号不配对报 E321，表达式不是恰好一条合法表达式或解析失败报 E322。递归经编译器既有 nodeDepth 预算限制。

## VM 指令、内存与异常

在 opcode 枚举末尾追加 `MS_OP_FORMAT_VALUE` 和 `MS_OP_BUILD_STRING`，同步元数据与既有 C 测试，不改变已实现指令编号。当前任务 27 后为 77 条，追加后为 79 条，满足 80 条软目标；任务文档中的 84 条是旧基线账面，不再适用。

`FORMAT_VALUE` 要求规格为 nil 或 str。nil 使用默认 spec；str 使用 Python 前端解析。值和规格在渲染期间继续由求值栈持有，成功创建结果后刷新可能因分配而变化的 frame/stack 指针，再弹输入并压入结果。失败保持既有异常展开路径，不吞咽 `__str__` 的 TypeError 或 OOM。

`BUILD_STRING` 校验段数与栈下溢，先检查总字节长度溢出并一次性分配结果，再按原顺序拷贝。所有输入在分配期间由求值栈保持为 GC 根；只在成功后统一弹栈。非法内部类型用断言防御，脚本可触发的格式与类型错误使用 ValueError。

## 测试与验收

采用 TDD：先确认未修改基线，再添加会因缺少编译支持而失败的 `tests/ms/fstring/` 验收脚本；opcode、Python spec 解析、编译指令和 VM 栈行为补入既有 C 测试。静态编译错误按 CLI 既有约定使用退出码 2，脚本运行时异常使用退出码 1。脚本覆盖任务列出的 basic、escape、format、nested、parity、静态与动态负例、try/except 异常断言，并保持 fmt、strings 回归。

最终在 Worktree 内执行 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整 `run_tests.py`，另做头文件自包含、格式、行宽、构建产物和 `git diff --check` 检查。只标记实际执行的验收项；Linux、macOS 和不可用的 sanitizer 明确记录为未验证。审查完整 diff 并修复范围内问题后合并 `main`，在 `main` 复测，再删除开发分支和 Worktree。
