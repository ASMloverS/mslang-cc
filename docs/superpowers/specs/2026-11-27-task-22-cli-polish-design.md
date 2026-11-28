# 任务 22：CLI 完善设计

## 背景与目标

任务 22 以 `docs/tasks/22-cli-polish.md` 为已确认的需求基线，交付 `-e`、脚本参数、可由管道驱动的 REPL、多行输入、表达式回显、`_` 绑定及历史记录。`mslang test` 仍只提供任务 34 的占位提示。

当前 `main` 的 Windows MSVC Debug 基线为 18/18 CTests、230/230 脚本通过。现有编译器已经定义并处理 `MS_COMPILE_REPL`，`MS_OP_PRINT_EXPR` 也已进入指令集；缺口是求值入口固定使用 `MS_COMPILE_DEFAULT`，且 VM 尚未执行该指令。

## 方案选择

1. 沿用现有编译与执行管线，增加接收编译标志的内部求值函数。默认 C API 继续传 `MS_COMPILE_DEFAULT`，REPL 传 `MS_COMPILE_REPL`。此方案改动最小，不复制 lexer/parser/compiler/VM 管线，也不扩大公共 C API，采用。
2. 在 REPL 中单独调用 lexer、parser、compiler 和 VM。可直接控制全部细节，但会复制 `ms_eval.c` 的诊断、GC 根和 proto 生命周期逻辑，不采用。
3. 把表达式包装成 `print(...)` 或把 `_` 绑定实现为源码重写。无法覆盖任意语句、会改变求值语义，也绕过既有指令，不采用。

## CLI 与参数

`src/cli/main.c` 保留进程入口、退出码和文件预检职责，新增内部 `MsCliMode` 与 `struct MsCliOptions`。解析规则严格按任务文档：首个非选项参数之后的参数不再解析；`-e` 后首项是片段、其余全是参数；未知选项、缺少片段和 `test` 返回 64；`--help`/`--version` 输出到 stdout 并返回 0。

脚本、`-e` 和 REPL 共用一个 `MsState`。求值前构造占位全局 `os = {"args": [...]}`，三项模式的 `args[0]` 分别为原脚本路径、`"-e"` 和 `""`。构造期间 list、dict、临时字符串和键都按公共根栈 API 保护，任一 API 失败立即 unwinding 并映射为 OOM；不改变任务 36 前的 `os["args"]` 访问约定。

## 内部求值与表达式回显

`src/vm/ms_eval.c` 增加内部 `msEvalSourceWithFlags`，原 `msEvalSource` 作为默认标志包装函数。声明放入 `vm/ms_state_internal.h`，仅供同仓库 CLI 使用；`include/mslang/state.h` 不增加接口。

VM 的 `MS_OP_PRINT_EXPR` 复用 `msObjectStr`，保证与 `print` 的默认字符串转换一致。值在转换完成前仍留在 VM 栈上作为 GC 根。nil 不输出也不写 `_`；非 nil 先写入全局 `_`，再输出字符串和换行。名称、转换结果等跨分配持有的对象使用 VM 根栈保护，输出失败或转换失败转为运行时错误。脚本和 `-e` 因使用默认标志而不会回显或改写 `_`。

## REPL 模块与终端边界

新增 `src/cli/ms_repl.{c,h}`。头文件使用指定 guard，自包含并只暴露配置、状态、初始化、销毁和运行接口。实现负责动态行缓冲、累积多行输入、历史容器和错误恢复；输入错误写 stderr，语法/运行时错误后继续，OOM 返回 3，EOF 返回 0。

新增 `src/platform/ms_terminal.{c,h}`，只提供 `FILE*` 是否连接终端的查询，把 Windows/POSIX 差异限制在平台目录。只有 stdin/stdout 都是 TTY 时显示并刷新 `>>> ` 和 `... `；管道模式不输出提示符。行编辑、原始终端模式和方向键仍属任务 42。

行读取使用定长 `fgets` 暂存区与 `msRealloc` 累积缓冲区，支持超过暂存区的行。EOF 时空缓冲区直接退出，非空缓冲区先执行一次再退出。非空且非纯空白输入在求值前加入历史。

多行完整性复用 lexer 扫描累积缓冲区，合计 `(`/`[`/`{` 深度。深度大于零续行；深度转负、出现词法诊断或扫描到 EOF 且深度为零时交给编译器。完整性检查用单独的结果通道报告诊断数组 OOM，避免把 OOM 误当成普通完整输入。

## 历史记录

默认上限 1000 条，连续重复输入只保存一次，超限时丢弃最旧项。启动时加载、正常退出时保存；`MSLANG_HISTORY` 覆盖默认路径，空值完全禁用；未设置时依次使用 `HOME`、`USERPROFILE`，都没有则不持久化。历史文件 I/O 失败不影响解释器运行，内存分配失败按 OOM 处理。销毁函数释放所有历史字符串、数组、路径和行缓冲。

每条历史以单行可逆编码保存：反斜杠 `\` 编码为 `\\`，LF 编码为 `\n`，CR 编码为 `\r`，物理换行只分隔条目。加载时逆向解码完整条目，再经统一的追加入口应用 cap 和连续 dedup；多行输入的边界不会因持久化而丢失或拆分。

## 测试驱动与验收

`run_tests.py` 使用 `.stdin`、`.cliargs`、`.env`，并支持可选 `.stdin2` 与 `.history`：默认仍执行脚本路径；`.cliargs` 的每行经 `shlex.split` 后组成完整 argv；`.stdin` 作为子进程标准输入；`.stdin2` 在历史用例第二轮替代首轮输入；`.history` 给出每轮运行后必须逐字匹配的历史全文；`.env` 合并进继承环境。子进程固定以仓库根为 cwd，保证 `.cliargs` 中的相对脚本路径稳定。

历史用例的 `.env` 使用 `{tmp}` 占位符。驱动器在 `build/` 下创建临时目录并替换该占位符。自定义路径与默认 HOME 路径用例运行两次以覆盖保存和重新加载，断言历史非空、无连续重复且不超过 1000 条；提供 `.history` 时每轮还精确比对全文。`repl_history_multiline` 首轮写入多行条目并以 `.history` 固定其 `\n` 单行编码，第二轮以空 `.stdin2` 立即 EOF，验证加载—保存往返不拆分条目并保持 cap/dedup。`MSLANG_HISTORY=` 的空值用例断言默认路径没有生成文件。最后清理临时目录，其它用例不启用该行为。

严格采用 TDD，先提交失败脚本和驱动支持，再分组实现参数、求值、REPL、回显与历史。`tests/ms/cli/` 使用独立夹具覆盖三种模式、全部退出码、无回显 `-e`、含空格参数、定界符续行、多行函数参数/import、词法错误恢复、运行时错误恢复、nil 与 `_`、历史去重/截断/重载、多行历史编码往返、help/version 和 test 占位。

完成后运行 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整脚本测试，并检查头文件自包含、构建产物、格式和完整 diff。本机不宣称 Linux、macOS 或 ASAN 已验证。通过后从主 Worktree 以非快进方式合并，在 `main` 复测，再删除任务 Worktree 和本地开发分支。
