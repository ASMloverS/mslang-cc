# 任务 24：模块系统与 import 设计

## 背景与目标

任务 24 以 `docs/tasks/24-modules-import.md` 和 `docs/language/05-modules.md` 为需求基线，交付三种 import 语句、脚本与 C 模块统一注册表、路径解析、单次执行缓存、循环导入、模块元数据、模块命名空间和 GC 支持。

现有 `src/object/ms_module.*` 已实现原生模块对象、属性表和 C 方法初始化，`src/api/ms_module.c` 已实现 C 模块注册；parser 已生成 import AST，opcode 已保留两条导入指令。编译器、VM、脚本文件加载和搜索路径尚未接线。本设计复用这些已有能力，不另建第二套模块对象。

本任务不实现任务 33 的动态库加载、任务 36 的 os 模块、任务 42 的完整平台层或任务 56 的 importlib 脚本接口，只提供它们约定的内部原语和挂接点。

## 方案选择

1. 复用现有模块对象，新增独立导入层，并让帧指向当前模块。该方案保持原生模块和脚本模块表示一致，改动边界清晰，采用。
2. 继续使用单一全局表，只给 import 返回 dict。实现较小，但无法提供模块身份、循环导入、独立命名空间和 `__name__`，不采用。
3. 把路径解析、注册表、编译执行和 VM 分派全部放进现有 VM 文件。文件依赖会高度纠缠，也不符合任务规定的模块层布局，不采用。

## 文件职责与对象模型

新增 `src/module/ms_module.{c,h}` 负责注册表、脚本模块构造、路径解析、导入执行和公开内部原语。新增 `src/platform/ms_path.{c,h}` 负责绝对化、规范化、拼接、目录名、文件检测和可执行文件目录定位，平台条件编译只出现在该实现文件。

保留 `struct MsModule` 的 `name` 与 `attrs` 字段。`attrs` 同时保存 `__name__`、`__file__`、`__doc__` 和顶层变量。原生模块的 `__file__` 为 nil，`__doc__` 取 `MsModuleDef.doc`；脚本模块的 `__file__` 为规范化绝对路径，`__doc__` 默认 nil。对象属性分派和 GC 遍历继续使用 `attrs`。

`MsState.builtinModules` 统一为 `MsState.modules`，该 dict 是 GC 根。现有 `msRegisterModule` 改经 `msModuleRegistryAdd` 注册，原生模块构造补齐 `__file__`。已有 `msModuleFind` 保留为注册表名键查找的兼容包装。

## 注册表与查找键

注册表键为字符串、值为 `MS_TYPE_MODULE` 对象。C 模块只使用注册名键。脚本模块使用规范化绝对路径键和导入路径原文名键，两个键指向同一对象。路径键决定缓存与循环导入身份；名键提供按名查找。相对导入名键冲突时保留先注册者，路径键冲突或同键异对象按运行时错误处理。

公开内部接口固定为：

```c
MsObject* msModuleRegistryFind(MsState* L, const char* key);
MsResult msModuleRegistryAdd(MsState* L, const char* key, MsObject* module);
void msModuleRegistryRemove(MsState* L, const char* key);
MsObject* msModulesLookupByName(MsState* L, const char* name);
MsResult msModulesImportPathFrom(MsState* L, const char* path, const char* importerDir, MsObject** outModule);
MsResult msModulesImportPath(MsState* L, const char* path, MsObject** outModule);
MsResult msModulesExecFile(MsState* L, MsObject* module, const char* filePath);
MsObject* msModulesNewMain(MsState* L, const char* scriptPath);
```

注册表写入与删除使用内部 dict 原语。模块对象跨分配、编译和执行期间必须由 GC 根栈保护；注册表中的模块由注册表根保活。

## 路径解析

`./` 与 `../` 前缀表示相对导入，只以导入方文件目录为基准；非文件 chunk 没有基准时抛 `ImportError`。其他路径先查注册表名键，再按 `MS_PATH` 目录顺序和安装目录 `lib/` 搜索。`MS_PATH` 每次导入重新读取，Windows 用 `;` 分隔，其他平台用 `:`，空段跳过。

每个目录候选先尝试 `<dir>/<path>.ms`，再尝试 `<dir>/<path>/__init__.ms`。命中后转成规范化绝对路径，折叠 `.` 与 `..`、统一为 `/`；Windows 注册表路径键小写化。脚本候选全部未命中处保留动态库候选挂接点，但不加载动态库。最终未命中抛含导入原文和候选路径的 `ImportError`。

安装目录取可执行文件目录上一级的 `lib/`。可执行文件定位失败时省略该目录，不覆盖已有异常。路径 C 字符串全部由 `msAlloc` 系列管理并在所有出口释放。

## 执行、缓存与失败回滚

首次脚本导入先创建模块并预置元数据，再同时注册路径键和名键，最后编译执行顶层代码。重复路径命中直接返回同一对象；执行尚未完成时命中即得到部分初始化模块，从而支持循环导入。

`msModulesExecFile` 在既有模块的 `attrs` 中执行文件。首次导入若编译或执行失败，删除本次添加的两个注册键并原样传播异常；重试会重新读取和执行。`msModulesImportPath` 以空导入方目录调用同一入口，供任务 56 使用。

直接运行脚本使用 `__name__ == "__main__"` 的主模块，主模块不进入注册表。REPL 和 `-e` 同样使用主模块，但没有脚本文件路径。同一状态的连续求值复用主模块，以保留 REPL 顶层变量。

## 编译器、VM 与全局名

`import "a/b/c"` 默认绑定末段 `c`，别名形式绑定别名。编译器发射 `MS_OP_IMPORT` 后复用现有名字存储逻辑。`from` 形式把路径常量与名字表常量编码到 `MS_OP_IMPORT_FROM`，再按序存储各名字；函数内导入使用局部槽，模块级导入写入模块属性。

`MsCallFrame` 增加 `struct MsModule* module`，函数对象记录定义模块。顶层帧持有当前模块，普通函数帧优先使用函数的定义模块，原始 Proto 调用可显式指定模块。`MS_OP_LOAD_GLOBAL` 先查当前模块 `attrs`，再查现有内建/C API 全局表；`MS_OP_STORE_GLOBAL` 写当前模块 `attrs`。该回退保留内建函数和嵌入 API 兼容性，同时隔离不同脚本的顶层变量。

`MS_OP_IMPORT` 从当前帧 `proto->sourceFile` 推导导入方目录并压入模块对象。`MS_OP_IMPORT_FROM` 导入后逐项读取属性并压栈，缺失属性抛含模块名和属性名的 `AttributeError`。两条指令的异常统一进入任务 23 的 VM 展开路径。

## 标准库与兼容调整

fmt、strings、math 继续通过 `msRegisterModule` 注册，但删除 v0.1 的全局同名预绑定；脚本测试改为显式 import。`os["args"]` 的 CLI 临时兼容结构保持，直到任务 36 替换为正式 os 模块。

现有 `msSetGlobal`/`msGetGlobal` 继续操作内建/C API 全局表，避免破坏嵌入接口。模块顶层变量由 VM 经当前帧模块访问，不再写入该共享表。

## 测试与验收

新增 `tests/ms/modules/` 和 `tests/fixtures/modules/`，使用 assert、print、`.env`、`.cliargs`、`.exit` 和 `.err` 覆盖任务文档全部用例。低层路径与注册表不变量补充到现有 C 测试体系。每阶段先运行新测试确认红灯，再写最小实现使其转绿。

最终运行 Windows MSVC static Debug、static Release、shared Debug 的完整构建、CTest 和脚本测试；执行头文件自包含、空白和构建产物检查。Linux、macOS 与当前平台不可用的检查明确记录为未验证，不伪报通过。
