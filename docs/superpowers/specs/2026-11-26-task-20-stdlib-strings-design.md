# 任务 20：标准库 strings 设计

## 背景与目标

任务 20 以 `docs/tasks/20-stdlib-strings.md` 为已批准的需求基线，交付 `strings` 的全部 21 个函数与 `builder` 构造器。字符串操作统一采用不可变 UTF-8、Unicode 码点索引和宽度语义；模块在 import 落地前经全局名 `strings` 暴露。

任务 19 已提供模块注册、`MsStrBuf` 和 UTF-8 原语。当前代码尚未实现 `docs/language/02-types.md` §4 的 str 方法，也尚未实现任务文档所依赖的 `MsTypeDef`/`msDefineType`/`msCInstanceData`。因此本任务还需交付 10 个重叠 str 方法及 Builder 所需的最小 C 自定义类型基础设施，但不提前实现任务 33 的动态加载或扩展示例。

隔离 Worktree 为 `.worktrees/task-20-stdlib-strings`，分支为 `task-20-stdlib-strings`。Windows MSVC Debug 基线为 18/18 CTests、170/170 脚本通过。

## 方案选择

1. 采用本设计：扩充共享 `ms_str_op` 算法层，strings 模块和 str 方法分别做薄封装；为 Builder 增加最小 C 类型注册、方法绑定和回收支持。语义只有一份，满足 Builder 的 C 类型验收要求，后续任务可复用。
2. 只在 `stdlib/strings` 内实现全部操作，并让 str 方法转发模块函数。文件较少，但对象层反向依赖标准库，且仍须重复处理接收者、列表装箱和 GC，边界不清晰，因此不采用。
3. 用脚本 class 或通用 `MsInstance` 模拟 Builder，推迟 C 类型机制。这样无法满足 `MsTypeDef`、实例数据区和 finalize 的明确要求，也会留下两套对象表示，因此不采用。

## 字符串算法与 Unicode 数据

在既有 `src/object/ms_str_op.{c,h}` 上追加任务规定的算法接口，保留已验证的缓冲与 UTF-8 原语。查找采用字节级朴素扫描，命中字节偏移只在对外返回时换算为码点索引；`contains`、前缀和后缀复用相同比较原语。切分返回指向输入的切片数组，由模块层立即装箱并释放数组。替换、重复、填充和大小写转换追加到调用方缓冲；修剪返回非 owning 视图。所有长度加法、乘法及数组分配检查溢出，算法失败只返回 `MsResult`。

`tools/gen_unicode_tables.py` 接收指定版本 `UnicodeData.txt`，只采用单码点 Simple Uppercase/Lowercase Mapping 字段，忽略多字符 SpecialCasing 和 locale 规则。生成 `src/object/ms_case_table.c`，包含升序映射记录和 Unicode White_Space 表；映射运行时先查精确码点，再支持等距连续范围与交错大小写对。生成产物入库并标明 Unicode 版本和生成命令，正常构建不访问网络。`title` 仅以 White_Space 分词，首码点大写、其余小写。

算法边界严格遵循任务总表：空分隔串按码点切分，`splitN` 的负数/零/一分别表示不限/空列表/原串；空查找串的索引与计数按码点边界；空 `old` 在每个码点边界插入；`trim` 的 cutset 是码点集合；负重复次数和非单码点 pad 在包装层报 ValueError。

## 模块封装与 str 方法

新增 `stdlib/strings/ms_mod_strings.{c,h}`，注册 21 个函数及 `builder`，并按 fmt 的模式把模块预绑定到全局 `strings`。包装层统一完成 argc、str/int/list 类型校验、算法调用、对象装箱和 OOM 转换。`join` 在确认所有元素均为 str 后计算并追加内容；`split`/`fields` 在构造 list 和元素期间保存并恢复 GC 根深度。所有取自字符串对象的指针只跨越纯 C 算法，不跨越会分配脚本对象的 API。

在 `src/object/ms_string.{c,h}` 增加类似 list/dict 的 `msStringMethod` 分派，并实现 `len`、`toUpper`、`toLower`、`split`、`join`、`contains`、`hasPrefix`、`hasSuffix`、`replace`、`trimSpace`、`indexOf` 共 11 个当前规格方法；`format` 属任务 19/28 的格式化协议，不在本任务新增。除 `len` 外的 10 个重叠操作与模块共用 `msStrOp*`。`msClassContainerMethod` 增加 str 分支，沿用既有 bound-method 调用约定，不向模块独有函数回填 str 方法。

## Builder 与最小 C 类型支持

新增公开 `include/mslang/ctype.h` 和内部 `src/object/ms_ctype.{c,h}`，按 `docs/language/09-c-api.md` §10 定义 `MsTypeDef`、`msDefineType`、`msCInstanceData`。`struct MsCType` 是带名称、实例大小、init/finalize/toString 回调和方法 dict 的 GC 对象；`struct MsCInstance` 与清零的数据区单次分配，其 `header.type` 指向对应 `MsCType`，tag 为既有 `MS_TYPE_C_TYPE`。类型对象由状态持有的 C 类型 list 根住，不引入模块属性写接口或动态加载。

属性查找对 C 实例返回绑定 C 方法，读写任意实例属性仍拒绝。`msVmCallObject` 支持内部构造入口，供 `strings.builder()` 创建实例；按任务 33 已写明的约定，同时让脚本调用 C 类型对象时分配实例并调用可选 `init`，无 `init` 时只允许零参数。`str()`/`print()` 调用 `toString`，缺省表示为 `<TypeName object>`；GC 遍历 C 类型的名称和方法 dict，释放实例时先调用 finalize，再释放整块对象。C 数据区不得持有脚本对象。

Builder 的实例数据只含 `MsStrBuf`。`write` 校验一个 str 参数、追加字节并返回接收者；`toString` 返回当前内容副本且不清空；`toString` 回调使 `str(builder)` 与 `print(builder)` 使用相同内容；finalize 仅释放 C 缓冲。千次写入测试验证均摊增长逻辑的正确性，不做时间断言。

## 错误、内存与 GC

参数个数和类型错误使用 TypeError，负 repeat 和非法 pad 使用 ValueError，分配失败统一转为 OOM。包装函数保存根深度并在所有出口恢复；切片数组和 `MsStrBuf` 由调用方释放，资源按获取逆序清理。C 实例数据区没有脚本引用，GC 不需要遍历实例 payload；类型对象及其方法表必须可达，确保存活实例的方法与回调元数据安全。

## 测试与验收

严格采用 TDD：先新增脚本并观察因模块、方法或行为缺失而失败，再写最小实现。`tests/ms/stdlib/strings/` 覆盖任务清单中的 case/search/split_join/replace/trim/pad_repeat/builder/parity，以及逐首个失败点拆分的 TypeError、ValueError 负例和 `.err` 类别断言；增加 GC 压力、Builder 表示和 C 类型公开嵌入验证。生成器用临时 Unicode 数据夹具验证范围合并与映射过滤，但最终脚本测试验证真实生成表。

完成后运行 Windows MSVC Debug（含 `/RTC`）、Release 和 shared Debug 的配置、构建、CTest、完整脚本驱动、生成表可复现检查、公开头自包含检查、构建产物检查和 `git diff --check`。本机不宣称 Linux、macOS 或 ASAN 已验证。审查完整 diff 并修复范围内问题后合并 `main`，在 `main` 复测，再删除任务分支和 Worktree。
