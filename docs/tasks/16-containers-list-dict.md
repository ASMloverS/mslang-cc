# 16 容器 list 与 dict

| 阶段 | 状态 | 依赖任务 |
|---|---|---|
| v0.1 | ✅ | [06 对象模型基础](06-object-model.md)、[09 最小可运行解释器](09-minimal-interpreter.md) |

## 任务目标

在任务 10 已提供的最小 `list` 动态数组、`dict` 插入序线性表和字面量构建之上，扩展 mslang 的两个可变容器类型——`list` 与常规插入保序、但允许墓碑复用例外的哈希 `dict`——不重新创建对象模块：

- 扩展对象模块 `src/object/ms_list.{c,h}` 与 `src/object/ms_dict.{c,h}`：完善 `struct MsList` / `struct MsDict` 的存储结构、扩容策略、查找/插入/删除算法；
- 补齐公开 C API 的容器部分（[09-c-api.md](../language/09-c-api.md) §5 的 `msNewList`/`msNewDict` 与 §6 的 `msLen`/`msListGet`/`msListSet`/`msListAppend`/`msDictGet`/`msDictSet`/`msDictContains`/`msDictDelete`）；
- 在已有 `MS_OP_BUILD_LIST` / `MS_OP_BUILD_DICT` 字面量路径上，接通 `MS_OP_APPEND` / `MS_OP_INDEX` / `MS_OP_SET_INDEX` / `MS_OP_DEL_INDEX` / `MS_OP_IN` 的 list/dict 语义（[08-vm-internals.md](../language/08-vm-internals.md) §2.2）；
- 增加容器方法集：`xs.append/insert/pop/remove` 与 `m.get/pop/keys/values/items/update`，以及下标、删除、`"a" in m` 与按值 `==` 的完整语义；维护并扩展内部 `msDictNext`/msList 只读遍历原语，脚本 `for-in` 迭代协议仍属任务 26。任务 10 已有的 `len(xs)` 和字面量行为保持可用。

完成后，脚本能写 `xs := [1, "two", 3.0]`、`m := {"a": 1}`，做下标读写（含负索引）、`del m["a"]`、键成员测试与方法调用，并通过 `tests/ms/containers/` 的 ms 脚本验证。切片（`xs[1:3]`）属任务 30，bytes/tuple/set 属任务 32，迭代协议（`for x in xs`）属任务 26，均不在本任务范围。

## 设计依据

- [02-types.md](../language/02-types.md)
  - §1 类型总表：`list` 可变动态数组、`dict` 可变哈希表且常规插入与覆盖保序；本任务的删除后重插/墓碑复用例外见详细设计 §3。
  - §2 真值规则：空容器 `[]`、`{}` 为假，其余为真。
  - §5.1 list 语义与示例：`append(4)`、`insert(0, "x")`、`pop()`、`remove("two")`、`len(xs)`。
  - §5.3 dict 语义与示例：字面量 `{k: v}`、下标写入、`del m["a"]`、`"a" in m`、方法 `keys() values() items() get(k, default) pop(k) update(other)`；键必须可哈希（不可变类型 + 定义 `__hash__` 的实例）。
  - §6 相等与哈希：`==` 按值比较；`int/float/bool/str/bytes/tuple` 递归按值且可哈希；`list/dict/set` 不可哈希。
- [03-syntax.md](../language/03-syntax.md) §6.1：下标 `a[i]`，负索引从尾部计数；切片 `a[i:j:k]` 本任务不实现（任务 30「切片与下标完善」）。
- [08-vm-internals.md](../language/08-vm-internals.md) §2.2：容器类指令清单；§3：对象模型（`MsObjectHeader`、`MsTypeTag` 中已有 `MS_TYPE_LIST`/`MS_TYPE_DICT`，所有值都是装箱 `MsObject*`）。
- [09-c-api.md](../language/09-c-api.md) §3：GC 根纪律（`msRootPush`/`msRootPop`，跨分配的局部 `MsObject*` 必须入根）；§5：值构造；§6：容器操作公开 API 签名；§8：错误处理约定（返回 `NULL` + 错误槽，`msRaiseTypeError` 等）；§9：`MsCFunction` 签名。
- [10-c-style.md](../language/10-c-style.md)：全部 C 接口遵循其规范（2 空格缩进、120 列行宽、K&R、指针星号贴类型、内部结构体不 typedef、堆分配只经 `msAlloc`/`msRealloc`/`msFree`、include guard）。
- [11-project-layout.md](../language/11-project-layout.md) §1：`src/object/` 与 `tests/ms/` 的目录位置；§5 路线图 v0.1：核心类型含 list/dict，v0.1 的 int 仅 int64（大整数属任务 31）。
- 任务 02（核心基础设施）提供 `msAlloc`/`msRealloc`/`msFree` 与 `MsResult`；任务 06（对象模型基础）提供 `MsObjectHeader`、`MsType` 类型对象与属性分派、按值比较 `msObjectValueEquals(MsState*, ...)`、哈希 `msObjectHash(MsState*, ..., uint32_t*)`、真值判定分派；任务 08（VM 执行核心）提供容器指令的分派点；任务 10（内建函数）已提供最小 list 动态数组、dict 插入序线性表、字面量构建及对应的 `len`/真值/表示支持。本任务扩展这些既有模块，不重新创建对象；完整哈希、方法、下标、删除、成员与相等能力，以及内部 `msDictNext`/msList 只读遍历原语的维护和扩展仍由本任务交付，脚本 `for-in` 迭代协议不在本任务范围。容器方法由 `msListMethod`/`msDictMethod` 按需创建，并缓存于 `MsState.listMethods`/`MsState.dictMethods`。

## 详细设计

### 1. 文件与模块边界

- 扩展任务 10 已有的 `src/object/ms_list.h`（guard `MSLANG_SRC_OBJECT_MS_LIST_H_`）与 `src/object/ms_list.c`：从最小动态数组补齐 list 全部操作。
- 扩展任务 10 已有的 `src/object/ms_dict.h`（guard `MSLANG_SRC_OBJECT_MS_DICT_H_`）与 `src/object/ms_dict.c`：把插入序线性表升级为哈希表并补齐 dict 全部操作。
- 两个头文件均自包含，包含 `<stdbool.h>` `<stdint.h>` 与任务 06 的对象模型头文件（`"object/ms_object.h"`）。公开 C API（`msNewList` 等）声明在 `include/mslang/container.h`，本任务在这两个既有 `.c` 文件中补齐完整实现。
- VM 侧保留任务 10 已接通的字面量构建分支，只补齐其余容器指令的 `case` 分支（任务 08 的分派循环内），调用本模块的语义函数；指令编码、取栈/压栈约定不变。
- 方法与 `len` 的挂接：list/dict 的类型对象在 `msNewState` 初始化时创建（任务 06）。本任务通过 `msListMethod`/`msDictMethod` 和既有属性分派按需创建 C 方法，分别以 `L->listMethods[4]`/`L->dictMethods[6]` 缓存；`MS_OP_LOAD_METHOD`/`MS_OP_CALL_METHOD` 负责绑定接收者。任务 10 已实现 `len` 内建对 `MS_TYPE_LIST`/`MS_TYPE_DICT` 的分派，本任务保持其语义并适配扩展后的存储。

### 2. MsList：动态数组

```c
struct MsList {
  MsObjectHeader header;
  MsObject** items;      // msAlloc'd element buffer, capacity slots
  int64_t    len;        // element count, 0 <= len <= capacity
  int64_t    capacity;   // allocated slots
};
```

不变量：`items == NULL` 当且仅当 `capacity == 0`；`len <= capacity`。

- 扩容策略：`capacity == 0` 时首次扩容到 4；此后 `len == capacity` 时倍增（4 → 8 → 16 …）。经 `msRealloc` 就地扩；OOM 时 `msRealloc` 返回失败，调用方走统一 OOM 路径，原缓冲区保持不变。
- 缩容策略：v0.1 不做缩容——`pop`/`remove`/`del xs[i]` 只减 `len`，不归还缓冲区（避免反复抖动；缩容列入性能路线图，见 [08-vm-internals.md](../language/08-vm-internals.md) §7）。
- 负索引归一化：脚本层索引 `i` 在进入存储前统一经 `msListNormalizeIndex(list->len, i)` 处理——`i < 0` 时加 `len`；归一化后仍在 `[0, len)` 外即越界。
- 元素所有权：容器持有对元素的强引用语义（无引用计数；任务 17 的 GC 标记时遍历 `items[0..len)`）。`pop`/`remove`/覆盖写只调整数组内容，不释放元素对象。

公开与模块内接口（`MsObject*` 参数为调用方持有的根，返回值遵循 09-c-api §3 的转移语义——立即消费或入根）：

```c
// Public C API implementations (declared in include/mslang/).
// msListGet returns NULL and raises IndexError-style error when out of range.
MsObject* msNewList(MsState* L, int64_t capacity);
MsObject* msListGet(MsState* L, MsObject* list, int64_t index);
void      msListSet(MsState* L, MsObject* list, int64_t index, MsObject* v);
void      msListAppend(MsState* L, MsObject* list, MsObject* v);

// Module-internal operations on the concrete struct (src/object/ms_list.h).
// All index parameters accept negative indices (normalized internally).
struct MsObject* msListGetValue(MsState* L, struct MsList* list, int64_t index);
MsResult  msListSetValue(MsState* L, struct MsList* list, int64_t index, MsObject* v);
MsResult  msListAppendValue(MsState* L, struct MsList* list, MsObject* v);
MsResult  msListDelete(MsState* L, struct MsList* list, int64_t index);
MsResult  msListInsert(MsState* L, struct MsList* list, int64_t index, MsObject* v);
MsObject* msListPop(MsState* L, struct MsList* list);              // removes the tail; error when empty
bool      msListRemove(MsState* L, struct MsList* list, MsObject* v);  // first occurrence by value
bool      msListContains(MsState* L, struct MsList* list, MsObject* v);
bool      msListEqual(MsState* L, struct MsList* a, struct MsList* b);

// Normalizes i into [0, len) accounting for negatives; returns false when out of range.
bool msListNormalizeIndex(int64_t len, int64_t i, int64_t* out);
```

- `msListInsert`：`index` 归一化后钳制到 `[0, len]`（越界不报错，插到端点，对齐 Python `list.insert` 语义）；`memmove` 右移尾部一格后写入。
- `msListPop`：空表时报运行时错误（"pop from empty list"）；否则返回 `items[--len]`。
- `msListRemove`：线性扫描，首个经 `msObjectValueEquals(L, element, v)` 判定相等的元素左移覆盖删除；未找到时报运行时错误（"list.remove(x): x not in list"），返回 `false` 且错误槽已置。
- `msListEqual`：长度不等即 `false`；逐元素经 `msObjectValueEquals(L, ...)` 递归按值比较；`a == b`（同指针）快速路径直接 `true`，同时作为自引用结构的递归终止保护（v0.1 简化：不检测更一般的引用环，极端嵌套自引用导致栈溢出属已知限制，列入路线图评估）。
- `msListContains`：与 `msListRemove` 同一扫描，只判存在性，供 `MS_OP_IN` 使用。

### 3. MsDict：常规插入保序的哈希表

采用 Python 3.7 式组合表（combined table 的稠密化变体）：**稠密条目数组 + 稀疏索引数组**。常规插入与覆盖的顺序由稠密数组下标保证，无需额外链表；删除后的墓碑复用是明确例外，遍历以当前稠密槽位顺序为准。

```c
struct MsDictEntry {
  MsObject* key;      // NULL = deleted slot (tombstone)
  MsObject* value;    // undefined when key == NULL
  uint32_t  hash;     // cached key hash, avoids rehash on resize
};

struct MsDict {
  MsObjectHeader      header;
  struct MsDictEntry* entries;    // dense storage and traversal order
  int64_t             entriesLen; // dense slot count, including tombstones
  int64_t             used;       // live (non-deleted) entries
  int64_t             fill;       // used + deleted entries
  int32_t*            indices;    // sparse open-addressing table, size = mask + 1
  int64_t             mask;       // indices size - 1; -1 when indices == NULL (empty dict)
};
```

- 索引数组长度为 2 的幂。`indices` 槽中的正数存稠密下标 + 1，`0` 表示空槽，负数 `-(稠密下标 + 1)` 表示墓碑。空字典 `entries == NULL`、`indices == NULL`，首次插入时初始化：索引数组 8 槽、稠密数组 8 条。
- 探测序列：`slot = hash & mask`，冲突时 `slot = (slot + 1) & mask`，即线性探测。表大小为 2 的幂且步长恒为 1，与表大小互质，因此最多 `mask + 1` 次探测即可保证遍历全部槽位；查找与重建均以此为上界，避免死循环。
- 负载因子：`fill * 3 >= (mask + 1) * 2`（约 2/3）时扩容：索引数组与稠密数组均倍增；扩容同时**压实**稠密数组——丢弃墓碑条目、按当前稠密槽位顺序重排存活条目、以缓存的 `hash` 重建索引数组（不重新求哈希）。压实保证墓碑不无限累积，且不额外改变存活条目的相对顺序。
- 删除：置 `entries[ix].key = NULL`、`value = NULL`，并把对应稀疏槽改为 `-(稠密下标 + 1)`（墓碑），`used--`，`fill` 不变；查找遇墓碑跳过，插入遇首个墓碑复用（`fill` 不变、`used++`）。`msDictDelete` 删除不存在的键时报运行时错误（供 `del m[k]` 与方法 `pop(k)` 区分调用）。
- 顺序语义：无可用墓碑时，新键追加到稠密数组尾部；覆盖已存在键只替换 `value`，不改变位置。删除后的插入可复用首个墓碑原有的稠密槽位，同键重插时可能因此回到原位置而非移到末尾。这是本任务明确规定的插入序例外与已知限制，不宣称与 Python 的删除后重插顺序完全一致。
- 键的哈希与相等：经 `msObjectHash(MsState* L, const MsObject* key, uint32_t* out)` / `msObjectValueEquals(MsState* L, const MsObject* a, const MsObject* b)` 分派。本任务对其提出两条硬性要求（此处显式声明为契约）：
  1. 数值统一：`1`、`1.0`、`true` 互相 `==` 且哈希相同（Python 规则），故 `m[1]` 与 `m[1.0]` 是同一个键；
  2. 不可哈希键（`list`/`dict`/`set` 及其他未支持标签）调用 `msObjectHash` 时报 TypeError 式运行时错误（"unhashable type: 'list'"）——错误在键入口处产生，dict 自身不做类型特判；当前 `class`/`instance` 使用身份哈希，与其身份相等语义一致。

```c
// Public C API implementations (declared in include/mslang/).
// msDictGet returns nil (not an error) when the key is missing.
MsObject* msNewDict(MsState* L);
MsObject* msDictGet(MsState* L, MsObject* dict, MsObject* key);
void      msDictSet(MsState* L, MsObject* dict, MsObject* key, MsObject* v);
bool      msDictContains(MsState* L, MsObject* dict, MsObject* key);
void      msDictDelete(MsState* L, MsObject* dict, MsObject* key);  // error when missing

// Module-internal operations (src/object/ms_dict.h).
MsResult  msDictSetValue(MsState* L, struct MsDict* dict, MsObject* key, MsObject* value);
MsObject* msDictGetValue(MsState* L, struct MsDict* dict, MsObject* key);
bool      msDictContainsKey(MsState* L, struct MsDict* dict, MsObject* key);
MsResult  msDictDeleteKey(MsState* L, struct MsDict* dict, MsObject* key);
bool      msDictEqual(MsState* L, struct MsDict* a, struct MsDict* b);
// Copies all live entries of src into dst, preserving src's current dense order.
MsResult  msDictUpdate(MsState* L, struct MsDict* dst, struct MsDict* src);
// Removes key and returns its value; returns NULL with error slot set when missing.
MsObject* msDictPop(MsState* L, struct MsDict* dict, MsObject* key);
// Iteration over live entries in current dense order: pass *cursor = 0 to start;
// returns false when exhausted. Callback-free design for VM/builtin use.
bool      msDictNext(const struct MsDict* dict, int64_t* cursor, MsObject** key, MsObject** value);
```

- `msDictEqual`：`used` 不等即 `false`；对 `a` 的每个存活键在 `b` 中查找（须用与插入相同的哈希/相等契约），值经 `msObjectValueEquals(L, ...)` 递归比较。同指针快速路径 `true`（同 3.2 节的递归保护约定）。
- `msDictNext` 是本模块唯一的迭代原语：`keys()`/`values()`/`items()`/`update` 与后续的 `for k, v in m`（任务 26）都建立在它之上。迭代期间**禁止结构性修改**（插入/删除/扩容）；v0.1 不做修改检测，行为未定义并在文档注明（修改检测的 version 标记列入路线图）。
- 内存：两块堆缓冲区（`entries`、`indices`）均经 `msAlloc`/`msRealloc`/`msFree`；扩容失败保持旧表可用，走统一 OOM 路径。

### 4. 下标读写与容器指令的语义接线

各指令在任务 08 的分派循环中按栈顶对象类型分派；本任务实现 `MS_TYPE_LIST`/`MS_TYPE_DICT` 两个分支（其他类型的下标语义——`str[i]` 等——由对应类型的任务负责）：

| 指令 | list 分支 | dict 分支 |
|---|---|---|
| `MS_OP_INDEX` | `msListGet`：负索引归一化，越界报 "list index out of range" | `msDictGet`；**键缺失报运行时错误**（"KeyError: <repr>"），与返回 nil 的 C API 语义区分：VM 分支先 `msDictContains` 判定，缺失才报错 |
| `MS_OP_SET_INDEX` | `msListSet`：同样越界检查 | `msDictSet`：存在则原位替换；不存在则常规追加，有可复用墓碑时按上述例外复用其稠密槽位 |
| `MS_OP_DEL_INDEX`（`del a[i]`） | 归一化 + 越界检查后左移删除 | `msDictDelete`，键缺失报错 |
| `MS_OP_IN`（`v in c` / `not in`） | `msListContains` 线性按值扫描 | `msDictContains` 键查找（含不可哈希键错误传播） |
| `MS_OP_BUILD_LIST n` | 弹 n 个元素，按栈序（即字面量序）填入 `msNewList(L, n)` | — |
| `MS_OP_BUILD_DICT n` | — | 弹 2n 个值（k, v 交替），按字面量序 `msDictSet` 填入 `msNewDict`；同键后者原位覆盖 |
| `MS_OP_APPEND` | `msListAppend`（推导式构建用，本任务接通指令，推导式语法属任务 27） | — |

- 越界、缺键、不可哈希键、类型错误（如对 int 下标）在 v0.1 均无异常对象：经 `msRaise*` 置错误槽，VM 中止执行返回 `MS_ERROR_RUNTIME`，CLI 退出码 1（任务 09 约定）。异常系统落地（任务 23）后这些错误点改为抛出对应异常对象，错误消息文本保持不变。
- 真值接线：任务 06 的真值分派对 `MS_TYPE_LIST`/`MS_TYPE_DICT` 分别以 `len == 0` / `used == 0` 判定；本任务保留并适配任务 10 已有的 `msListLen`/`msDictLen` 内联访问器（头文件 `static inline`，直接读字段）。
- 切片操作数（`MS_OP_SLICE`）遇到 list 时分派到任务 30 的实现；本任务中该指令对 list/dict 一律报 "not subscriptable with slice" 占位错误，任务 30 落地后替换。

### 5. 容器方法集

方法以 `MsCFunction` 实现（签名见 09-c-api §9）。`msListMethod`/`msDictMethod` 查静态名称/函数表，按需创建方法对象并缓存到 `MsState`；脚本侧经既有属性分派与 `MS_OP_LOAD_METHOD`/`MS_OP_CALL_METHOD` 取得绑定方法（`MS_TYPE_BOUND_METHOD`）调用。`argv[0]` 约定为接收者（self）。参数个数与类型不符时报 TypeError 式错误并返回 `NULL`。

list 方法缓存 `L->listMethods[4]`：

| 方法 | 语义 | 错误 |
|---|---|---|
| `append(v)` | 尾部追加，返回 nil | OOM |
| `insert(i, v)` | `msListInsert`（负索引归一化 + 钳制），返回 nil | `i` 非 int 报 TypeError |
| `pop()` | `msListPop`，返回尾元素 | 空表报 "pop from empty list" |
| `remove(v)` | `msListRemove`，返回 nil | 未找到报 "x not in list" |

dict 方法缓存 `L->dictMethods[6]`：

| 方法 | 语义 | 错误 |
|---|---|---|
| `get(k)` / `get(k, default)` | 命中返回值，未命中返回 default（缺省 nil）；**不报错** | 键不可哈希照常报错 |
| `pop(k)` / `pop(k, default)` | 命中则删除并返回其值；未命中时有 default 返回 default，否则报 "KeyError" 式错误 | 同上 |
| `keys()` | 按当前稠密槽位顺序（常规插入保序，墓碑复用例外）把所有键装入新 list 返回 | OOM |
| `values()` | 同上，装值 | OOM |
| `items()` | 同上，每个条目装为 2 元素 list `[k, v]`（tuple 在任务 32 才存在；届时是否切换为 2 元素 tuple 由任务 32 决定，本任务固定为 list） | OOM |
| `update(other)` | `other` 须为 dict；按 `other` 的当前稠密槽位顺序逐条 `msDictSet`，返回 nil | `other` 非 dict 报 TypeError |

- `keys()`/`values()`/`items()` 返回的是**新 list 快照**（非视图），对结果 list 的修改不影响原 dict；迭代期间修改原 dict 的行为见 3.3 节 `msDictNext` 的约定。
- 方法实现复用第 2、3 节的模块内函数，自身只做参数校验与装箱/拆箱。
- `len(xs)`：任务 10 已实现内建 `len` 的 `MS_TYPE_LIST`/`MS_TYPE_DICT` 分派，本任务在扩展存储后保持其语义。
- 字面量 `[]`/`{}`/`{k: v}` 的词法与语法已属任务 03/04 的范围（`{}` 恒为空 dict，与 [02-types.md](../language/02-types.md) §5.4 一致）；任务 10 已接通 `MS_OP_BUILD_*`，本任务保持字面量行为并在扩展后的存储上验证。

### 6. 相等与哈希接线

- `msObjectValueEquals(MsState* L, ...)` 对 `MS_TYPE_LIST`/`MS_TYPE_DICT` 分派 `msListEqual`/`msDictEqual`，使 `[1, [2]] == [1, [2]]` 与 `{"a": [1]} == {"a": [1]}` 递归按值成立。dict 相等**不**要求插入序一致（键集合与逐键值相等即可），与 Python 一致。
- list/dict 不可哈希：`msObjectHash(MsState* L, ...)` 的默认分支报 "unhashable type"。因此 `[1] in m`、 `m[[1]] = 2`、`d := {[1]: 2}` 字面量均为运行时错误。
- `nil`/`bool`/`int`/`float`/`str` 作为键的哈希与相等由对象模块实现；`class`/`instance` 使用身份哈希。本任务的 dict 测试覆盖标量键类型混用（含 `1`/`1.0`/`true` 同键契约）及身份哈希。

### 7. 内存与 GC 纪律

- 全部堆分配经任务 02 的 `msAlloc`/`msRealloc`/`msFree`；容器析构（任务 17 GC 落地前的 `msCloseState` 全量回收路径，见任务 09）由 `msListReleaseStorage`/`msDictReleaseStorage` 释放 `items` 或 `entries`/`indices`，随后释放对象本体。
- 根纪律（09-c-api §3）：`msListAppend`/`msDictSet` 等可能触发扩容分配的函数，其 `v`/`key`/`value` 参数由调用约定保证是根（VM 求值栈上的值天然是根）；跨分配存活的局部 `MsObject*`（如 `MS_OP_BUILD_DICT` 循环中已弹出栈的键值对）必须 `msRootPush` 暂存、用完 `msRootPop`（LIFO）。`keys()`/`items()` 构建期间，结果 list 与中间条目同样入根。
- 为任务 17 留口：当前提供 `msListReleaseStorage`/`msDictReleaseStorage` 释放容器自有缓冲区；GC 标记阶段的 list `items[0..len)` 与 dict 存活 key/value 子对象遍历仍属任务 17，本任务未实现标记-清除。

## 实现步骤

1. 扩展任务 10 的 `src/object/ms_list.h` / `ms_list.c`：保留 `struct MsList`、`msNewList` 与容量管理，补齐 `msListGet`/`msListSet`、负索引归一化及其余操作。验证：既有字面量构建保持通过，并新增 `xs[0]`/`xs[-1]` 读取与越界负例。
2. 在既有 `MS_OP_BUILD_LIST` 和真值/`len` 分派上，接通 `MS_OP_INDEX`、`MS_OP_SET_INDEX`、`MS_OP_DEL_INDEX` 的 list 分支。验证：字面量、下标读写、`del xs[i]`、`len(xs)`、空表真值为假的脚本断言。
3. 实现 `msListInsert`/`msListPop`/`msListRemove`/`msListContains`，通过 `msListMethod` 懒创建 `append`/`insert`/`pop`/`remove` 方法并缓存到 `MsState.listMethods[4]`，接入既有属性协议与方法绑定。验证：方法行为与参数错误的脚本断言（含负例退出码 1）。
4. 扩展任务 10 的 `src/object/ms_dict.h` / `ms_dict.c`：把线性条目存储升级为组合表，完成查找/插入/删除/扩容压实算法并补齐公开 C API 与 `msDictNext`。验证：既有字面量构建保持通过，并覆盖下标读写、键缺失、常规插入/覆盖保序及墓碑复用后的当前稠密槽位顺序输出。
5. 在既有 `MS_OP_BUILD_DICT` 上，接通 `MS_OP_INDEX`/`MS_OP_SET_INDEX`/`MS_OP_DEL_INDEX`、`MS_OP_IN` 的 dict 分支与 `MS_OP_IN` 的 list 分支。验证：`"a" in m`、`1 in xs`、`not in`、`del m["k"]` 的脚本断言。
6. 实现 dict 方法（`get`/`pop`/`keys`/`values`/`items`/`update`）与 `msDictUpdate`/`msDictPop`，由 `msDictMethod` 懒创建并缓存到 `MsState.dictMethods[6]`，复用既有属性协议与方法绑定。验证：每个方法的正常路径、缺省参数形式与错误路径脚本断言。
7. 注册 `msListEqual`/`msDictEqual` 到 `msObjectValueEquals` 分派，实现同指针快速路径。验证：嵌套容器按值相等/不等、`m1 == m2` 与插入序无关、数值键统一（`m[1]` 与 `m[1.0]` 同键）的脚本断言。
8. 根纪律复查与内存收尾：构建与方法实现中跨分配的局部对象入根核对；`msCloseState` 后分配计数归零（任务 09 的统计口径）。验证：Windows MSVC Debug `/RTC1` 跑全部脚本与 C 测试，无运行时检查报告或分配计数泄漏。
9. Windows MSVC Debug/Release 构建验证，`run_tests.py` 与 CTest 全绿；Linux/macOS 与 ASAN 验证不在本机结果内。

## 测试方案

本任务晚于任务 09，一律使用 ms 脚本测试（`testing` 模块在任务 40 才存在，本阶段用内建 `assert` + `print` 自断言；负向用例以 `<name>.exit` 同伴文件声明预期退出码 1，由 `run_tests.py` 驱动，见任务 09 的设施约定）。脚本与同伴文件已随实现交付。

测试文件清单（`tests/ms/containers/`）与覆盖点：

- `list_basic.ms`：字面量（空表、异构元素 `[1, "two", 3.0]`）、`len`、正/负索引读、`xs[i] = v` 写、越界读写的负例在独立脚本；真值（`assert(not [])`、空表为假）；末尾 `print("list basic ok")`。
- `list_methods.ms`：`append` 扩容跨多次倍增（如追加 100 个元素后逐值断言）、`insert(0, v)`/`insert(-1, v)`/越界钳制、`pop()` 返回尾元素、`remove(v)` 删首个匹配、删除不存在值的负例（独立脚本）、`del xs[i]`（含负索引）；嵌套 list 的元素操作。
- `dict_basic.ms`：字面量（空 `{}`、多键）、下标读写、原位替换不改插入序、`del m["k"]`、`len(m)`、空 dict 真值为假；键类型混用（int/float/bool/str/nil 若可哈希则以任务 06 定名为准）；`m[1]` 与 `m[1.0]`、`m[true]` 同键契约。
- `dict_order.ms`：交错插入/替换/删除后重建，验证常规插入与覆盖保序；删除后重插按墓碑复用规则验证当前稠密槽位顺序，压实仍保持该顺序。`keys()`/`values()`/`items()` 的快照均与固定期望 list 用 `==` 比对，不以 Python 删除后重插顺序作为期望。
- `dict_methods.ms`：`get(k)`/`get(k, d)` 命中与未命中两路径、`pop(k)`/`pop(k, d)`、`update(other)` 的追加与覆盖语义、`items()` 返回 2 元素 list 的 list 且元素可再下标。
- `membership.ms`：`v in xs`（按值线性扫描，含嵌套 list 元素）、`k in m`、`not in`；对非容器使用 `in` 的负例（独立脚本）。
- `equality.ms`：`[1, [2, "x"]] == [1, [2, "x"]]`、长度不等、元素不等、dict 相等与插入序无关、dict 值不等、list 与 dict 互不相等、`==` 不修改操作数。
- 负例脚本（各配 `<name>.exit` 声明退出码 1，并以 `.err` 校验错误消息子串）：`list_index_oob.ms`、`list_set_index_oob.ms`、`list_del_index_oob.ms`、`list_pop_empty.ms`、`list_remove_missing.ms`、`dict_key_missing.ms`、`dict_delete_missing.ms`、`dict_pop_missing.ms`、`dict_unhashable_key.ms`、`dict_literal_unhashable_key.ms`、`dict_method_unhashable_key.ms`，以及 list/dict 各自的 `method_arity_error.ms` 与 `method_type_error.ms`。

每个负例同时用 `run_tests.py` 的退出码检查覆盖到错误槽 → `MS_ERROR_RUNTIME` → CLI 退出码 1 的完整链路；`.err` 同伴文件进一步校验 stderr 中的稳定错误消息子串。

## 本地验证与已知限制

- Windows x64、MSVC 14.38.33130：Debug（`/RTC1`）与 Release 均完成构建，`python run_tests.py` 均为 **137/137**，`ctest --output-on-failure` 均为 **14/14**；两种配置的构建产物检查均通过，Debug 的 `git diff --check` 通过。
- 公开头文件构造函数声明由 `tests/c/test_object.c` 的公开签名检查覆盖：补声明前编译失败，补声明后 `test_object` 通过；既有 `publicContainerApi` 行为测试覆盖构造、读写、删除、缺键和参数错误。
- 未在 Linux/macOS 上构建或运行，未运行 ASAN；`/RTC1` 与分配计数断言不等价于 ASAN，不能据此声明其他平台或 ASAN 已验证。
- 既有范围限制不变：删除后重插可复用墓碑原稠密槽位，不与 Python 的重插顺序完全一致；不检测一般引用环的递归相等；`msDictNext` 遍历期间结构性修改未做版本检测；完整 GC 子对象标记属任务 17。

## 验收标准

- [x] `src/object/ms_list.{c,h}` 与 `src/object/ms_dict.{c,h}` 存在，guard 分别为 `MSLANG_SRC_OBJECT_MS_LIST_H_` / `MSLANG_SRC_OBJECT_MS_DICT_H_`，头文件自包含；代码通过 10-c-style 检查（2 空格缩进、120 列、K&R、星号贴类型、`struct MsList`/`struct MsDict` 不 typedef、堆分配只经 `msAlloc`/`msRealloc`/`msFree`）。
- [x] [09-c-api.md](../language/09-c-api.md) §5/§6 的 list/dict 公开 API（`msNewList`/`msNewDict`/`msLen`/`msListGet`/`msListSet`/`msListAppend`/`msDictGet`/`msDictSet`/`msDictContains`/`msDictDelete`）全部在 `include/mslang/container.h` 声明并落地，语义与文档一致（`msDictGet` 缺键返回 nil）。
- [x] `MS_OP_BUILD_LIST`/`MS_OP_BUILD_DICT`/`MS_OP_APPEND`/`MS_OP_INDEX`/`MS_OP_SET_INDEX`/`MS_OP_DEL_INDEX`/`MS_OP_IN` 的 list 与 dict 分支接通，负索引归一化正确，越界/缺键/不可哈希键经错误槽以退出码 1 失败。
- [x] dict 组合表的常规插入与覆盖保序；删除后重插允许复用墓碑原稠密槽位，这是明确例外，不要求与 Python 重插顺序完全一致。`keys()`/`values()`/`items()` 反映当前稠密槽位顺序，压实保持存活条目的相对顺序（脚本断言覆盖）。
- [x] 方法集完整且语义与 [02-types.md](../language/02-types.md) §5.1/§5.3 一致：`append`/`insert`/`pop`/`remove` 与 `get`（含 default）/`pop`（含 default）/`keys`/`values`/`items`（2 元素 list）/`update`；`len` 对两种容器正确；空容器真值为假。
- [x] `==` 对 list/dict 递归按值比较，dict 相等与插入序无关；list/dict 作键报 "unhashable type"；数值键统一契约（`1`/`1.0`/`true` 同键）成立。
- [x] 跨分配存活的局部 `MsObject*` 全部遵守根纪律；`msCloseState` 后无残余分配计数；Windows MSVC Debug `/RTC1` 全量测试通过，构建产物只落在 `build/`。
- [x] `tests/ms/containers/` 下「测试方案」全部清单项实现并全数通过，`python run_tests.py` 退出码为 0；负例脚本以预期退出码 1 失败并校验 `.err` 子串。
- [x] Windows MSVC Debug/Release 构建、137 个脚本和 14 个 CTest 均通过。
- [ ] Linux/macOS Debug/Release 构建与测试（本机未验证）。
- [ ] ASAN 构建与运行（本机未验证）。
- [x] 无 TBD/TODO 占位；实现已对齐 `msObjectValueEquals(MsState*, ...)`、`msObjectHash(MsState*, ..., uint32_t*)`、内部 `...Value` 操作与 `MsState` 方法缓存的实际定名。
