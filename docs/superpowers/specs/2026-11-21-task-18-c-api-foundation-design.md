# 任务 18：C API 基础与嵌入示例设计

## 背景与目标

任务 18 以 `docs/tasks/18-c-api-foundation.md` 和 `docs/language/09-c-api.md` 为已批准的需求基线。交付八个自包含公开头文件、全部 v0.1 API、可自动判定的嵌入示例，以及静态/共享库导出配置。嵌入方只包含 `<mslang/mslang.h>` 并链接 `mslang`，即可执行脚本、交换值、调用函数、访问属性、处理错误并控制 GC。

现有代码已经实现部分公开命名的状态、容器、属性和错误函数，也已有任务 17 的显式根栈与 GC 控制。本任务复用并迁移这些实现，不建立第二套对象模型。扩展模块、C 自定义类型、异常类、bytes/tuple/set 和大整数仍属后续任务。

## 方案选择

1. 在现有 VM/object 文件中继续补充公开函数。改动较少，但公开适配、参数校验与内部算法继续混杂，且无法形成任务要求的 `src/api/` 边界。
2. 新建独立 C API 对象层，再把脚本值转换成另一组句柄。隔离表面较强，却会增加所有权、身份比较和 GC 根管理的重复逻辑，风险最高。
3. 采用本设计：新建 `src/api/` 薄适配层，现有公开函数迁移到对应文件，内部继续调用既有具体类型接口。仅向 VM/eval 增加少量内部入口，让字符串执行和可调用对象调用复用既有管线。该方案保留对象身份和 GC 语义，改动边界清晰。

## 公开头文件与导出

`include/mslang/` 包含 `version.h`、`state.h`、`object.h`、`container.h`、`call.h`、`error.h`、`gc.h` 和 `mslang.h`。`version.h.in` 继续由 CMake 生成 `version.h`，并集中定义 `MS_API`：构建共享库时导出库符号，使用共享库时导入符号，其他平台使用默认可见性，静态构建为空。所有公开声明使用 `MS_API`，每个公开函数都有英文契约注释。

`state.h` 定义 `MsResult` 和 `MsConfig`，`object.h` 定义仅含 v0.1 可观察类型的 `MsTypeTag`。内部完整类型标签改名为 `MsObjTag`，保留内部扩展标签及 `MS_TYPE_STRING` 等既有枚举值；公开 `msTypeOf` 显式映射为 `MS_TYPE_STR` 等公开值。内部字符串长度助手改名为 `msStringByteLen`，把 `msStringLen` 留给公开 API。`MsState` 和 `MsObject` 只以不透明 typedef 出现在公开头中。

伞头按 version、state、object、container、call、error、gc 顺序包含。既有 `msDelAttr` 虽非任务 18 的最小清单，但已是公开 API，保留并移至 `call.h`，避免无意删除功能。

## 状态、执行与全局变量

`src/api/ms_state.c` 负责生命周期、配置、版本、执行和全局变量；`src/ms_version.c` 的实现迁入此处。`msNewStateWithConfig` 在创建状态后应用正的 `gcThresholdBytes`，NULL 或非正值使用默认值；配置不新增任务外字段。

把 `src/vm/ms_eval.c` 的编译执行主体提炼为内部源码执行入口，公开 `msEvalStringAs` 直接提供源码与 chunk 名，`msEvalString` 使用 `<string>`，`msEvalFile` 只负责读取文件后进入同一入口。诊断、语法错误、OOM 和 Proto 根保护沿用现有逻辑；文件错误使用 `msRaiseOSError` 记录 OS 原因。

`msGetGlobal` 和 `msSetGlobal` 在适配层把 C 字符串转为内部字符串，并通过临时根保护名称和值。缺失全局返回 nil；空指针或分配失败设置错误。状态内部错误与格式化辅助函数保留在 VM 状态模块，公开错误入口迁至 `ms_error.c`。

## 对象、容器、调用与错误

`ms_object.c` 实现单例、数字、字符串、list/dict 构造、类型查询和转换。`msAsBool` 使用既有真值规则；int/float 按脚本数值转换规则处理，拒绝其他类型；字符串返回内部 NUL 结尾缓冲，长度按字节计算。所有构造函数在 NULL 状态或 OOM 时遵守公开错误约定。

`ms_container.c` 复用 `msList*Value`、`msDict*Value` 和字符串运算符。既有 list/dict 公开包装迁入此文件。下标错误、键缺失、不可哈希键和类型错误保持脚本语义；字符串拼接在操作前保护两个操作数。

`ms_call.c` 复用属性内部实现，并新增内部 VM 调用入口，统一处理脚本函数、C 函数和 bound method。`msCallObject` 校验参数数量与 argv，在调用期间将 callable 和实参压入根栈，恢复根栈后返回结果。`msCallMethod` 先取得方法，再以接收者作为首参调用；class 实例的方法绑定与脚本一致。属性查询对缺失属性报错，`msHasAttr` 对普通缺失返回 false 且不遗留错误。

`ms_error.c` 实现错误查询、取出、清除、任意错误对象设置及格式化 raise。`msRaise` 保留传入对象的身份并让它进入状态 GC 根集，因此状态错误槽由当前的 `struct MsString*` 扩展为 `struct MsObject*`；现有字符串错误消息和结果码行为不变。`msRaiseOSError` 使用 `strerror(sysErrno)` 附加系统原因。格式化分配失败统一转为 OOM。

## GC 与所有权

`src/api/ms_gc.c` 提供公开根栈和 GC 控制包装，直接委托任务 17 的 `msGcRootPush/msGcRootPop/msGcDisable/msGcEnable/msGcCollect`。公开 `msRootPush` 为 void，扩容失败由内部入口设置 OOM；空弹继续作为嵌入方编程错误触发调试断言。手动收集不受禁用计数影响。

调用方持有的对象在任意后续分配前必须入根；API 实参和调用 argv 在执行期间由实现保护；返回值在下一次分配前有效。适配层中每个跨分配存活的局部对象都必须有明确根配对，错误路径恢复同一个根栈深度。

## 测试与验收

采用 TDD。新增 `tests/c/test_c_api.c`，先覆盖头文件与生命周期、构造转换、全局、容器、错误、调用、属性、配置和 GC 根保护，再实现对应适配层。既有 C 测试同步适配内部重命名，不改变语言行为。

扩展 `examples/embed_demo.c` 为八步集成测试，并新增 `tests/fixtures/embed_fib.ms`。CTest 注册无参与文件参数两组嵌入测试；`tests/ms/c_api/fib.ms`、`globals.ms` 及预期输出验证脚本侧一致性。静态与共享构建都实际编译、链接并运行嵌入示例。

最终运行完整 Debug/Release 构建、CTest、全部脚本和构建产物检查，并检查 `git diff --check`。本机只声明 Windows MSVC 验证结果；Linux、macOS 和 ASAN 不在本机验证范围内。审查完成且全绿后合并 `main`，在 `main` 复测，再删除任务分支和 Worktree。
