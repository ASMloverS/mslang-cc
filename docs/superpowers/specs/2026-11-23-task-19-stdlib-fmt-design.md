# 任务 19：标准库 fmt 设计

## 背景与目标

任务 19 以 `docs/tasks/19-stdlib-fmt.md` 为已批准的需求基线，交付 `fmt.sprintf`、`fmt.printf`、`fmt.fprintf`，同时建立后续 C 标准库共用的静态模块注册机制，以及供任务 28 复用的格式化中间表示和渲染引擎。脚本在 import 落地前直接通过全局 `fmt` 调用模块函数。

现有代码已经预留内部 `MS_TYPE_MODULE` 标签，具备 C 函数、dict、属性分派、GC 根栈和公开 C API。UTF-8 码点原语、模块对象、模块注册表和实例 `__str__`/`__repr__` 分派尚未实现。Windows MSVC Debug 基线为 18/18 CTests 通过。

## 方案选择

1. 采用本设计：按任务文档拆分公开注册 API、模块对象、共享格式引擎和 fmt 薄封装；复用现有 dict、C 函数、VM 调用和 GC。边界稳定，任务 20、21、28 可直接复用。
2. 把 fmt 直接写成三个内建全局函数，不做模块对象和注册表。改动较少，但不满足 `fmt.sprintf` 调用形式，也会让后续模块重复实现基础设施。
3. 在 `stdlib/fmt` 内一次完成解析、数值转换、UTF-8 和字符串缓冲。文件集中，但任务 28 无法共享引擎，且容易产生两套不一致的格式化语义，因此不采用。

## 模块注册与对象模型

新增自包含的 `include/mslang/module.h`，定义 `MsCFunction`、`MsMethodDef`、`MsModuleDef` 和 `msRegisterModule`，并加入公开伞头。现有内部 `MsCFunction` typedef 移至该公开头，`vm/ms_function.h` 改为复用，避免重复定义。公开 `MsTypeTag` 尾部追加 `MS_TYPE_MODULE`，`msTypeOf` 显式映射已有内部标签。

`struct MsModule` 使用既有对象头，持有模块名 str 和属性 dict。构造模块时，将每个 `MsMethodDef` 包装为既有 C 函数对象，并写入 `__name__`、`__doc__` 与方法表。`MsState` 新增 `builtinModules` dict 作为内部 GC 根；`msRegisterModule` 负责重复名检查、构造和注册，`msModuleFind` 按名字查询。注册失败保留既有错误类别，分配失败转为 OOM。

属性读取、存在性检查和方法加载都查询模块属性 dict；写入和删除模块属性报 AttributeError。GC 遍历标记模块名和属性 dict，对象大小计算覆盖 `struct MsModule`。`msStdlibRegisterAll` 在内建函数注册之后运行，先注册 fmt，再把模块对象预绑定到全局名 `fmt`；状态初始化失败时沿用统一关闭路径。

## 字符串与表示协议

`src/object/ms_str_op.{c,h}` 先交付 `MsStrBuf`、`MsStrSlice`、缓冲四件套和任务 20 约定的 UTF-8 编解码、码点计数、字节偏移换算原语。缓冲增长只经 `msRealloc`，所有长度加法与容量翻倍检查溢出；OOM 由调用方转换为状态错误。任务 20 后续只追加字符串算法，不重复这些基础定义。

将现有内建表示层提炼为内部 `msObjectStr`/`msObjectRepr` 入口，保持 nil、数字、字符串、list/dict 和缺省实例表示不变。对用户实例，隐式查找只走类方法表：`__str__` 优先，缺省时尝试 `__repr__`，再回落既有缺省表示；方法必须返回 str，否则 TypeError。内建 `str`、`print` 与 `%v` 共用此入口，保证 `fmt.sprintf("%v", x) == str(x)`。这里只实现任务 19 需要的表示协议，不提前实现任务 25 的其他魔术方法或继承。

## 共享格式引擎与 Go 前端

`struct MsFormatSpec` 和 `msFormatValue` 的字段、签名严格遵循任务 19 与任务 28 的约定。引擎以临时 `MsStrBuf` 完成基本文本、符号和进制前缀、精度、宽度与对齐，再追加到调用方缓冲。字符串精度和宽度按 Unicode 码点处理；`=` 与数值零填充在符号及进制前缀之后填充。整数转换显式处理 `INT64_MIN`，负数非十进制输出负号加绝对值数字。浮点经 C locale 下的 `snprintf` 生成，支持引擎为任务 28 预留的类型字母、填充码点与对齐方式；Go 前端仍只开放任务 19 的封闭动词集。

`msFormatGo` 单遍扫描格式串，原样复制字面字节，解析 flags、width、precision 和 verb。宽度或精度上限为 `INT32_MAX`；`%%` 不消耗参数且拒绝修饰；参数不足或多余均报 ValueError。宽度存在且无 `-` 时显式右对齐。`%t` 校验 bool 后脱糖为字符串，`%q` 按任务规定引用并转义，`%p` 使用 `uintptr_t` 生成小写十六进制地址文本；三者仍通过引擎应用字符串修饰。

引擎、临时文本对象和 Writer 调用遵守根栈深度保存与恢复。格式串内部指针只在不发生分配的扫描期间使用。`MsStrBuf` 由调用方持有并在所有出口释放。

## fmt 封装、输出与错误

`stdlib/fmt` 只负责参数校验、调用 `msFormatGo`、装箱和输出。`sprintf` 返回完整 str；`printf` 用一次 `fwrite` 写 stdout，不加换行、不主动 flush，返回写入字节数，短写或流错误报运行时错误；`fprintf` 要求 Writer 具有可调用的 `write(str)`，完整结果只调用一次，并透传其 int 返回值。

格式语法、非法动词、参数个数和非法类型组合按任务矩阵报 ValueError；格式串类型、Writer 形状及 `write` 返回类型报 TypeError；分配失败报 OOM。负向脚本以退出码 1 验证，错误消息保留 `ValueError:`、`TypeError:` 等类别前缀。

## 测试与验收

采用 TDD，先新增会失败的脚本测试，再逐层实现。`tests/ms/stdlib/fmt/` 覆盖任务清单中的全部动词、旗标、Unicode 宽度与精度、类型矩阵、实例表示、printf 精确 stdout、fprintf 单次写入、所有指定负例，以及模块只读属性和 GC 压力。公开模块注册和对象存活通过既有 C API/嵌入测试补充验证，不替代脚本验收。

完成后运行 Windows MSVC Debug（含 `/RTC`）与 Release 的全量构建、CTest、脚本驱动、共享库消费、构建产物检查和 `git diff --check`。本机不宣称 Linux、macOS 或 ASAN 已验证。审查完整 diff 并修复范围内问题后合并 `main`，在 `main` 复测，再删除任务分支和 Worktree。
