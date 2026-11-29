# 任务 25：class 继承与魔术方法设计

## 背景与目标

任务 25 以 `docs/tasks/25-class-inheritance.md` 为权威契约，在现有 class、异常、容器、GC 和模块系统上交付单继承、显式 `super`、静态方法继承、完整魔术方法分派、子类类型判定、脚本异常子类和方法版本传播。任务 26/29 只消费本任务确定的 `__iter__`/`__next__`/`__enter__`/`__exit__` 查找约定，其指令不在本任务实现。

不增加多继承、元类、反射运算、内置非异常类型继承、`isinstance` 元组形式、嵌套函数内 `super` 或任务 67 的内联缓存。既有 `__init__` 返回值忽略、绑定方法身份比较、默认实例表示和 C API 行为保持兼容。

## 方案选择

1. 扩展现有 `MsClass`、`MsException`、编译器和 VM 调用通路。保留当前对象身份、异常布局和模块语义，按任务契约补齐继承字段与协议入口，采用。
2. 为可继承类新增一套平行对象和属性层。会复制任务 15/23 的存储、GC 和调用逻辑，并造成异常与 C API 双轨分派，不采用。
3. 先把全部内建类型和 C 扩展类型重写成统一可继承对象。影响范围远超任务边界，且任务明确禁止继承内建非异常类型，不采用。

## 当前实现适配

现有 `struct MsClass` 已有 `base`，内建异常也都是 `MsClass`；任务文档较旧的“纯 `MsType` 异常”假定不适用于当前代码。实现将 `MsClass` 改为内嵌 `MsType`，把基类链统一到 `type.base`，并用 `MS_TYPE_FLAG_SCRIPT_CLASS` 与 `MS_TYPE_FLAG_EXCEPTION` 分类；内建异常初始化同步设置这些字段。异常实例仍通过 `MsException.instance.klass` 识别，`header.type` 继续指向内建 instance 类型，避免破坏任务 23 的对象布局、GC 大小计算和错误通道。

统一脚本调用入口使用现有 `msVmCallObject`，不新增 `msVmCallValue`。`msObjectStr`/`msObjectRepr` 保留在 `src/vm/ms_builtin.{c,h}`；需要调用脚本的通用对象协议集中在 `ms_class.c`，经 `msVmCallObject(L, &L->main, ...)` 执行，避免对象模块依赖 VM 分派内部状态。VM 当前协程上的嵌套调用继续使用既有调用约定。

`MsCType` 保持独立布局，不作为脚本基类；脚本类判别必须先排除 C 类型，不能将其强制解释为 `MsClass`。

## 类型、继承与方法查找

`struct MsType` 增加 `base` 与 `flags`；`struct MsClass` 以 `struct MsType type` 为首成员，保留 `methods`、`statics`，增加 `methodVersion` 和直接 `subclasses` 动态数组。`struct MsFunction` 增加 `homeClass`，普通函数置 NULL，加入实例方法表时记录定义类。所有新增指针和数组元素纳入 GC 遍历，子类数组在类释放时释放。

编译器先发射基类表达式，无基类时压 nil，再按现有顺序发射实例/静态方法对和静态方法数。`MAKE_CLASS` 的栈底因此多一个 `baseOrNil`。运行时只接受 nil 或合法类对象；脚本类和异常类可继承，内建非异常类型、C 类型和其他值抛 `TypeError`。新类注册到脚本基类的直接子类表，并计算异常标志。

`msClassFindMethod`/`msClassFindStatic` 沿单继承链线性查找。实例属性顺序为固定异常属性、动态属性、MRO 实例方法、MRO 静态方法；类属性顺序为 MRO 静态方法、MRO 实例方法。`GET_ATTR` 与 `LOAD_METHOD` 共用同一查找规则。`msClassAddMethod`/`msClassAddStatic` 在每次新增或覆盖后调用 `msClassNoteMethodChanged`，递归递增自身和全部子类版本。

## super 编译与运行

新增 `MS_OP_LOAD_SUPER Bx`。编译器仅允许实例方法体中的 `super.name(args)`，发射 `LOAD_LOCAL 0`、`LOAD_SUPER name`、实参和 `CALL_METHOD`。顶层、静态方法、嵌套函数/lambda、单独 `super`、只取 `super.name` 而不调用均产生编译错误，退出码 2。

运行时以当前帧函数的 `homeClass` 为定义类，从其基类开始只查实例方法，命中后形成既有 `[recvSlot=self, callable]` 栈形。无基类或方法缺失抛 `AttributeError`。继承来的方法仍使用其定义类作为起点，保证多层链解析稳定。

## 魔术方法协议

魔术名字在 `MsState` 初始化时驻留并作为 GC 根。`msMagicFind` 只沿实例类的 MRO 查实例方法表，不查动态属性和静态方法，普通实例与脚本异常实例共用。

有状态协议入口统一负责调用和返回值检查：

- `__str__`/`__repr__` 返回 str；`__bool__`、比较和 `__contains__` 返回 bool；`__len__` 返回非负 int，负值抛 `ValueError`；`__hash__` 返回 int；`__int__`/`__float__` 返回对应类型。
- 真值依次为 `__bool__`、`__len__`、既有真值规则。所有跳转、逻辑运算和 `bool()` 使用同一可失败入口。
- 相等先做指针快捷路径，再按左后右查 `__eq__`；`__ne__` 缺省时取 `__eq__` 反值。序比较只查左操作数。哈希用于 dict 和 `hash()`，定义 `__eq__` 而无 `__hash__` 时在类创建完成处警告一次并保持身份哈希。
- 算术和位运算只查左操作数，无一元以外的反射分派；`pow` 与运算符共用。下标、成员判断、长度、转换、打印和 `callable()` 全部接入对应协议。
- 实例调用经 `__call__`，接收者作为首参；无协议时维持 `TypeError`。`__init__` 沿 MRO 继承，返回值仍忽略。

容器键比较和哈希也必须走有状态入口，确保脚本定义的相等/哈希与运算符一致；纯对象既有入口保留给非脚本值和不需要脚本调用的底层路径。

## 类型判定与异常子类

实现 `msClassIsSubclass` 和公开签名 `msIsInstance`，并接通 `isinstance`/`issubclass`。类自身属于其子类判定；参数不是类时抛 `TypeError`。元组形式不在本任务范围。

脚本异常子类通过统一基类链识别，并用 `msExceptionNew` 分配 `MsException`。若 MRO 中存在自定义 `__init__`，创建异常实例后以 self 为首参调用；没有自定义构造时保留任务 23 的 0/1 参 message 协议。动态属性、固定异常属性、`raise`、异常匹配、链式异常和默认字符串继续复用现有实现，自定义 `__str__` 优先于默认异常表示。

## 测试与验收

先建立未修改代码的 Debug 基线，再按继承、super、表示/真值/转换、比较/哈希、运算/容器/调用、异常子类和 C API/GC 分组添加失败测试。新增 `tests/ms/inheritance/` 与 `tests/ms/magic/`，覆盖任务文档列出的全部正例、编译负例和运行时负例；移除任务 15 已失效的“继承未支持”负例。测试不使用任务 26 之后才交付的语法。

低层不变量补充到现有 C 测试：MRO 与版本传播、`homeClass`、魔术名存活、`msIsInstance`、异常布局、容器键协议和 GC 压力。每组先确认预期失败，再实现至通过，并运行相关回归。

最终在 Worktree 内完成 Windows MSVC static Debug、static Release、shared Debug 的构建、CTest 和完整 `run_tests.py`；执行格式、头文件自包含、构建产物和 `git diff --check` 检查。只有实际执行的项目标记完成，Linux、macOS 与不可用的 sanitizer 明确记录为未验证。全绿后更新任务状态和验证记录，再合并回 `main`，删除开发分支并移除任务 Worktree。
