# URGE CRuby C++ Binding Generator

本目录保存由 `core/` 头文件导出的 CRuby 胶水代码。整条链路只读取 `core/**/*.h`，
不依赖 CRuby VM 私有结构，也不修改任何引擎源码。

```
core/**/*.h ──gen_api_json.py──▶ bind/api_reference.json ──generate_binding.py──▶ bind/autogen/binding_*.{h,cc}
                                                                    └────────▶ bind/autogen/binding_init.{h,cc}
bind/api_reference.json ──▶ bind/viewer/   只读查看器（UI + 命令行查询）
bind/cruby_utils.{h,cc}   ← 手写运行时层（不生成）
```

**`bind/autogen/` 是纯派生物**：里面每个文件都由 `generate_binding.py` 从 IR 写出，
没有源，删掉就能重建，也不要手改。手写的那一半（`cruby_utils`、`cruby_main`、
`script_loop`、`binding_win32api`）留在 `bind/` 里，生成器不碰。

CRuby 解释器来自 `third_party/ruby`（4.0.0），CMake 目标为 `ruby-static`，其
`target_include_directories` 是 `PUBLIC`，所以只要链接它就能 `#include "ruby.h"`。

## 解释器启动契约（4.0 与 1.9.3 的分界）

`bind/cruby_main.cc` 手工驱动 VM，不走 `ruby_options()`，因此
`ruby_process_options()` 里那几步必须自己补上，缺一步就是运行期缺方法/缺常量：

```cpp
ruby_init();                 // rb_call_inits()：C 侧 Init_* 全部跑完
Init_enc();                  // enc/encdb.c：Encoding::UTF_8 等常量
Init_ext();                  // dmyext.c：核心构建下是空实现，保持顺序一致
rb_call_builtin_inits();     // array.rb / hash.rb / kernel.rb 等 builtin iseq
```

- 漏 `Init_enc()`：`Encoding::UTF_8` 未初始化，脚本里任何
  `str.encoding == Encoding::UTF_8` 都 NameError。
- 漏 `rb_call_builtin_inits()`：`Array#sum`、`Hash#transform_values` 这类
  「用 Ruby 写的核心」全部 NoMethodError。
- 三个符号都不在公开头文件里，靠 `extern "C"` 手写声明（定义分别在
  `inits.c`、`enc/encdb.c`、`dmyext.c`）。

**CRT 可以是静态版（`/MT`）。** Ruby 的 Win32 层靠 `win32/win32.c` 里的
`__pioinfo` 维护 fd 表，用于 socket↔fd 关联和 fcntl 模拟。DLL CRT 下这张表在
`ucrtbase.dll` 里，靠扫描 `_isatty` 的机器码定位；静态 CRT 下表就在本镜像中，
`libucrt.lib` 直接定义 `__pioinfo`，`win32/win32.c` 走另一条分支直接引用它。
两条路径都要保留——顶层 `CMakeLists.txt` 现在把整棵树设为 `MultiThreaded`
（静态 CRT），单独的 Ruby 构建仍可用 `/MD` 加扫描路径。

## 运行方式

**正常情况什么都不用做**：`cmake -S . -B build` 会在配置阶段自动把胶水推到最新
（见下节）。手动跑只在调试生成器时需要：

```bash
python bind/gen_api_json.py          # core/**/*.h  → bind/api_reference.json
python bind/generate_binding.py      # IR       → bind/autogen/binding_*.{h,cc}
```

两个脚本都可用第一个位置参数覆盖默认路径（`gen_api_json.py <output.json>`、
`generate_binding.py <ir.json> <output_dir>`）。除 `meta.generated_at` 外，重复运行
结果逐字节一致；`.cc` 的重跑是幂等的（见「特殊绑定」）。

两者重跑时都**先比后写**，所以「重复运行」在磁盘上是一次真正的空操作：内容不变就
不碰文件（连 mtime 都不动）。`gen_api_json.py` 打印 `Generated …` / `Unchanged …`
以区分两种情形。这也意味着手动重跑生成器不会白白触发一轮重编译。

另有只读的 `--digest [json]`：不带参数打印「当前头文件会产出的 IR」的 sha256，
带路径则打印该文件同样算法（已剔除 `generated_at`）的摘要，两种结果可直接比较。
它不写任何文件，是下节判断「需不需要重新生成」的依据。

## 自动生成（配置期触发，`bind/gen_binding.cmake`）

顶层 `CMakeLists.txt` 在 `add_subdirectory(bind)` **之前** `include` 这个脚本，
于是每次 configure 都会评估一次，但**只在产出真的会变时才写出文件**：

```
core/**/*.h ──gen_api_json.py──▶ api_reference.json ──generate_binding.py──▶ autogen/binding_*.{h,cc}
```

两级缓存，各自一个 stamp 文件：

| 文件 | 内容 | 回答的问题 |
| --- | --- | --- |
| `bind/.gen_stamp` | 头文件产出的 IR 摘要 + 两个生成器脚本的 md5 | 输入变了没有 |
| `bind/.glue_stamp` | 每个 `autogen/binding_*` 的 md5 + 它来自哪个 IR 摘要 | 磁盘上的胶水还对得上 IR 吗 |

判断顺序：

1. `.gen_stamp` 与当前输入不同（含**生成器脚本自身被改**）→ 重生成 IR；
2. 即便输入没动，也把磁盘上的 IR **按内容重新摘要**（`generated_at` 除外）与头文件
   的摘要比一次 —— 手改过的、或来自别的树的 IR 会被抓出来，重生成；
3. `.glue_stamp` 对不上（生成物被手改、或 IR 刚被重写）→ 重跑胶水生成器。

**为什么这套机制能省下重编译**：MSBuild 关心的是时间戳，不是内容。只要不写出
文件，`binding_*.cc` 的 mtime 就不动，`urge-binding` 一个 TU 都不会重编。所以
关键不是"少跑几次生成器"，而是**绝不写内容不变的文件**——两个生成器都实现了这个
性质，而且是流水线能成立的前提：

- `generate_binding.py` 的 `write_text()` 先比后写，字节相同就一个字符都不写；
- `gen_api_json.py` 的 `write_document()` 按**剔除 `generated_at` 后的内容**比较。
  这一步不能省：`generated_at` 每次都变，若按原始字节比，未变的 IR 也会被重写，
  而所有 `binding_*` 都依赖 IR，等于每次都全量重编。

实测（`bind/` 下的生成物，随导出类增长）：

| 场景 | 结果 |
| --- | --- |
| 连跑两次配置 | 第二次起只打印 `glue up to date`，生成物内容与 mtime 全部不动 |
| 之后构建 | `urge-binding` 零 TU 重编（按 `.obj` mtime 逐文件核对） |
| **删掉两个 stamp**（模拟全新克隆）→ 配置 | 两个生成器都跑了，但生成物 mtime **一个都没动**，构建仍零重编 |
| 给某个类加一个导出方法 → 配置 | 只重写该类、以及引用它的那几个类的文件，其余不动 |
| 还原该方法 → 配置 | 同样只动那几个，IR 摘要回到原值 |

也就是说，「冷启动」和「改动」都不会放大成重编译；代价与改动面成正比。

> 用 `grep -c binding_` 数构建日志里的重编数是错的——链接命令行也会列出所有 `.obj`
> 名字。要判断某个 TU 是否真的重编，得比对 `build/bind/urge-binding.dir/` 下 `.obj`
> 的 mtime。

新增一个导出类的完整流程因此只有一步 `cmake -S . -B build`：脚本在
`add_subdirectory(bind)` 之前就写好了 `binding_<name>.cc`，`bind/CMakeLists.txt`
的 `file(GLOB ... CONFIGURE_DEPENDS)` 随即把它收进 `urge-binding`。

### 残留文件清理（类被删除后）

**规则**：一个类不再出现在 IR 里，它的 `binding_<name>.{h,cc}` 就会被删除。同一个
配置里完成，不需要人工 `rm`。

这条规则不是可选的整洁性要求，而是构建正确性的前提。`bind/CMakeLists.txt` 是
`file(GLOB ... "*.cc")`，所以遗留文件**仍会被编译**——而它是对着已经不存在的 API
生成的，于是构建在一个人根本没编辑过的文件上失败。实测过：`core/graphics/gpu.h` 里的
`Gpu*` 系列被删到只剩一个未导出的 `GPUDevice` 之后，`bind/` 里留下 **62 个**
`binding_gpu_*` 文件，全部无法编译。

判据是 **IR，不是「`core/` 里有没有同名类」**。两种说法在下面这一种情况下不同，且
按 IR 判定是刻意的：

- 类还在 `core/` 里，但已不再导出 —— 算「没了」。它的胶水还调用得到那个类，可是
  没有任何人调用这份胶水，而它已经停止跟随头文件演变（改名、改签名都不会再反映
  进来）。留着是死代码，改错了则编译失败。

改名会被当成「旧的没了 + 新的来了」，于是同一次运行里删旧建新。

**手写内容不构成保护**：一旦条目没了，就没有文件可以把手写块拼接回去，所以它们随
文件一起删除。删除时会把它标出来，不会静默：

```
  removed 2 file(s) whose entry is gone from the IR:
    binding_table.cc  [had hand-written glue]
    binding_table.h
```

若这类内容还想要，唯一去处是把种子补进 `generate_binding.py` 的 `HANDWRITTEN_SEED`
（`binding_table.cc` / `binding_input.cc` 就是这样保住的）——但那是「类回来了」时的
路径，类真被删掉之后没有自动可恢复副本，**未被 git 跟踪的生成物删掉就没了**。

两道安全护栏：

- IR 为空（某个头文件解析失败会让解析器静默跳过类）时**不做清理**，只打印
  `WARNING: the IR lists no entries -- skipping the stale-file sweep`。否则一次
  解析事故会清空整个目录；
- 只删首屏带 `Generated by bind/generate_binding.py` 横幅的文件。手写的
  `binding_something.cc` 只因为名字像生成物，会被保留并打印
  `kept …: not generated by this script`。


## IR 查看（`bind/viewer/`）

脚本作者查 API 用的只读查看器，数据源就是 `api_reference.json`。不参与编译，
`bind/CMakeLists.txt` 只 glob `*.cc`，不会把它带进构建。

```bash
python bind/viewer/viewer.py serve           # 127.0.0.1:8770，实时读 IR 并开浏览器
python bind/viewer/viewer.py embed           # 写 viewer/api_embed.js，供 file:// 双击打开
python bind/viewer/viewer.py show Sprite     # 命令行：一个类的完整 Ruby 面
python bind/viewer/viewer.py search bitmap   # 命令行：按名字/签名/参数/类型检索
python bind/viewer/viewer.py stats            # 汇总计数 + 未能导出项
```

- `index.html` 优先 `fetch("../api_reference.json")`（相对 `viewer/` 上一级）；`file://`
  下 fetch 被禁止，自动退回 `api_embed.js` 快照。页面右上角标出 `live` / `embedded`。
- 呈现规则对 IR 做了三类收敛，规则与 `viewer.py` 一一对应：
  属性读写对合并为一条记录（读取侧显示 `Sprite#bitmap`，写入侧 `Sprite#bitmap = value`）；
  模块属性由 `functions` 里的一对 `attr: true` 条目折回单条（IR 中模块**没有**
  `attributes` 字段，与类不同）；默认值按脚本字面量呈现（`nullptr→nil`、`{}→[]`/`""`、
  `255.f→255.0`），未映射的形状原样保留。
- `serve` 只绑定 `127.0.0.1`，因为它把 `bind/` 暴露成无鉴权的 HTTP。
- 查看器**只读** IR，从不改写 `core/`、`api_reference.json` 或任何生成物。
  详细用法见 `bind/viewer/README.md`。

## 构建

```bash
cmake -S . -B build                                  # 仅当生成文件数量变化时需要
cmake --build build --config Debug --target urge-binding
```

`URGE_BINDING_IR_FILE` 可指定独立的 IR 路径，避免覆盖工作区中已编辑的 API 文档；
`URGE_BINDING_GLUE_DIR` 可指定独立的胶水生成目录。共享生成 stamp 的同一 checkout
应串行生成，不能同时重写不同配置的输出。

产物 `build/bind/Debug/urge-binding.lib`（静态库）。`bind/CMakeLists.txt` 用
`file(GLOB ...)` 收集 `*.cc`，与 `core/CMakeLists.txt` 一致；CMake 在 configure 时冻结
文件列表，所以**新增/删除** `binding_*.cc` 后必须重跑一次 `cmake -S . -B build`，否则
链接会报 `LNK2019`/`LNK2001`。

`urge-binding` 是纯胶水库，不含入口点。宿主（`app/`）负责 `ruby_init()` /
`ruby_sysinit()` 之后调用 `binding::InitBindings()`；Ruby 与引擎循环的驱动不在本库内。

## 输入与导出范围

- 只扫描 `core/**/*.h`；`meta.source_headers` 记录全部被扫描文件。
- 类声明前带 `URGE_BINDING()` 标记的类进入 IR；类体内同样带标记的成员（构造函数、
  方法、`ATTR(...)`、`MARSHAL_*`、`KLASS_EQUAL`）才导出，其它声明忽略（`Drawable`、`IniFile`、
  `Config` 等不导出）。
- 构造函数与其它成员同一规则：**只有带 `URGE_BINDING()` 标记的才导出**。参数含内部
  C++ 类型（`ZValue`、`glm::vec*`、`SDL_Surface*`、`DrawParam`）的标记声明不导出，
  只记入 `unsupported`。
- `Singleton<T>` 派生的类（`Graphics`、`Input`，脚本常量 `MODULE_CLASSES`）进入
  `modules`，其余进入 `classes`。模块可通过类声明前的
  `URGE_BINDING(Name : "URGE::Clipboard")` 指定 Ruby 常量路径。
  IR 的 `name` 记录完整路径，绑定文件名和 C++ 符号仍使用 `cpp_name`。
- 每个 C++ 基类都必须有独立的 Ruby 类与 `Init*Binding()`。派生类只注册自己声明的
  成员，**禁止**把父类方法复制注册到派生类；父类 VALUE 必须用
  `rb_const_get(rb_cObject, rb_intern("Parent"))` 取得，不能传 `rb_cObject`。
- `ATTR(type, name)` 展开为 Ruby 的 `name` 与 `name=`。urge 的 `ATTR` 常带内联函数体
  （读写共用一个实现，读路径返回 `std::optional`），胶水统一按 `Attr_<name>(...)`
  调用，不关心它是声明还是内联定义。

当前规模：21 个类 + 4 个模块；无跳过项（未被 `URGE_BINDING()` 标记的内部构造不再进入
IR，例如 `Node()`、`Image(SDL_Surface*)`、`Vector2/3/4(glm::vec*)`）。

## 可空参数（`RefPtr<T>` 与 `MaybePtr<T>`）

`core/common/definition.h` 里 `MaybePtr<T>` 就是 `RefPtr<T>` 的别名，**类型相同、契约不同**：
它只用于告诉生成器这个参数接不接受 `nil`。

| 头文件写法 | Ruby 侧传 `nil` | 生成物 |
| --- | --- | --- |
| `RefPtr<T>` | `TypeError: wrong argument type nil (expected T)` | `CheckObject<urge::T>(...)` |
| `MaybePtr<T>` | 通过，C++ 收到 `nullptr` | `CheckMaybeObject<urge::T>(...)` |

**默认是必填。** 于是「参数不能为空」这条契约从 `core/` 的 `throw` 搬到了边界上：
`RefPtr<T>` 参数在引擎里**不需要**再判空，对应的 `if (!x) throw ...` 一律删除；只有真正
接受 `nil` 的参数才写 `MaybePtr`，引擎自己继续处理空指针。

判据就是原来的 `throw`：有 `if (!x) throw` 的参数 = 必填（保留 `RefPtr`，删 `throw`）；
没有的 = 可空（改 `MaybePtr`）。例外按「会崩」判，即使没有 `throw` 也算必填：
`Bitmap::UpdateWithImage`、`Node::Render`、`ComputePass3D::SetTarget`、
`AnimationStack3D::AddLayer`、`Viewport(RefPtr<Rect>)`——它们直接解引用参数。

`ATTR` 同理：`ATTR(RefPtr<T>, X)` 的 setter 拒绝 `nil`，`ATTR(MaybePtr<T>, X)` 允许。
宏因此多一个末位参数（`CheckObject` / `CheckMaybeObject`），见 `cruby_utils.h` 的
`BINDING_ATTR_OBJECT*`。

错误类别刻意用 `TypeError` 而不是 `RGSSError`：`rb_check_typeddata` 对任何别的错误类型
本来就是这个答案，`nil` 只是又一个「类型不对」的值。

## 数据类型与分配器（重要）

`RB_DEF_TYPE(Klass)` 为 `NativeWrapper` 生成 `kKlassDataType`，包含释放、大小统计和压缩更新回调，
头文件里用 `RB_DECL_TYPE(Klass)` 声明。每个类在 `rb_define_class` 之后**必须**调用：

```cpp
rb_define_alloc_func(klass, ClassAllocate<&kKlassDataType>);
```

即使 Ruby 侧存在父类，也必须为每个类单独注册自己的分配器：`ClassAllocate<&kParentDataType>`
分配出的对象在 `CheckObject<Child>` / `WrapOwnedObject` / `_load`（内部走
`rb_check_typeddata(v, &kChildDataType)`）时会被判定为 "wrong argument type"；`_load` 用
`rb_obj_alloc(self)`，类缺少分配器时 Marshal 反序列化必然失败。

`WrapOwnedObject` 在弱缓存未命中时通过 `type.wrap_struct_name` 反查 `rb_const_get(rb_cObject, ...)`，因此
**Ruby 类名必须与 C++ 类名一致**并注册在顶层。

模块（`Graphics`/`Input`）没有 C++ 实体，其头文件**不**声明 `RB_DECL_TYPE`。

### 派生类的类型链（`RB_DEF_TYPE_INHERIT`）

`rb_check_typeddata` 判定的依据是 `rb_data_type_t` 自身的 `parent` 链
（`rb_typeddata_inherited_p`，见 `third_party/ruby/error.c`），**既不是** C++ 的继承关系，
**也不是** Ruby 的类层级。所以 `Node#parent=`（要 `kNodeDataType`）拿到一个 `Viewport` 的
VALUE 时会抛 `wrong argument type Viewport (expected Node)`，哪怕 `Viewport : public Node`。

生成器因此按 IR 的 `cpp_parent` 选宏：

| 情形 | 生成物 |
| --- | --- |
| 基类**已导出** | `RB_DEF_TYPE_INHERIT(Viewport, Node);`，即 `kViewportDataType.parent = &kNodeDataType` |
| 基类未导出（`Object`、`Singleton<T>`） | `RB_DEF_TYPE(Klass);`，parent 为 `nullptr` |

- 判据是 `cpp_parent in model.by_cpp_name`，与 `check_base_order` 用的是同一个条件：
  只有本库自己定义的数据类型才连得起来。
- `RB_DEF_TYPE_INHERIT` 展开出 `&k<Base>DataType`，所以该类的 `.cc` 必须 include
  `binding_<base>.h`；`generate_cc` 会自动加上（即使没有任何声明提到基类）。
- 链是**向上单向**的：`GetObject<Node>` 接受 `Viewport`，但 `GetObject<Viewport>` 依旧拒绝
  `Node`；`Bitmap`（`: Disposable`）对 `Node` 参数也照旧被拒——继承没有把检查放宽成
  「什么都收」。
- 由此嵌套 Viewport 才在 Ruby 侧可达（`inner.parent = outer`）；此前这条路径完全不存在，
  region 局部 scissor 的嵌套逻辑无法实测。

## CRuby 兼容层契约

所有 API 均来自 `bind/cruby_utils.h`：

```cpp
RB_FUNC(Class_method) { /* int argc, VALUE* argv, VALUE self */ }
ParseArgs(argc, argv, "ifso", &integer, &number, &string, &object);
EXC_BEGIN { /* urge 调用 */ }
EXC_END;
return SetupSelfData(self, object.get());
```

`ParseArgs` 格式字符及其写入的 C++ 类型：

| 字符 | 写入类型 | 说明 |
| --- | --- | --- |
| `o` | `VALUE` | 任意对象（`nil` 也是合法 VALUE） |
| `i` | `int32_t` | 用 `int32_t`/`int` 承接 |
| `u` | `uint32_t` | 用 `uint32_t` 承接 |
| `l` | `int64_t` | |
| `p` | `uint64_t` | |
| `s` | `std::string` | 任意可 `to_str` 的对象 |
| `z` | `const char*` | 以 NUL 结尾的 C 字符串 |
| `f` | `double` | |
| `b` | `bool` | |
| `n` | `std::string` | Symbol 或 String |
| `r` | `void*` | 原始缓冲区指针（String 内部指针） |
| `\|` | — | 标记其后的参数为可选 |

注意：`i`/`u` 写入的是 32 位整数，承接变量必须声明为 `int`/`int32_t`（Windows/MSVC 上
`long` 恰好 4 字节，但 LP64 平台是 8 字节，会产生未定义行为），禁止用 `long` 承接。

不得使用 `rb_scan_args`、`mrb`、`MRB_*`、`RB_ARGS_*`、`DefineClass`、
`RB_DATATYPE_*`，也不得手工访问 `argv[i]`。对象通过 `GetObject<T>(value, kTDataType)`
转换，返回对象通过 `WrapObject(ptr, kTDataType)` 转换（`nullptr` 返回 `nil`）。

返回 `std::string` 默认用 `rb_enc_str_new(ptr, len, rb_utf8_encoding())`——长度显式，
不依赖 NUL 结尾。方法标记 `URGE_BINDING(Binary: true)` 时改用
`rb_ascii8bit_encoding()`（ASCII-8BIT），保留 NUL 与非 UTF-8 字节；该注解仅用于
`std::string` 返回值，IR 方法条目记录 `"binary": true`，其它返回类型会报生成错误。
实例方法、静态方法、模块函数及各重载/默认参数分支均按自己的注解生成；未标记的文本
返回值保持 UTF-8。带 `URGE_EXCEPT` 的 `std::string` 方法若记录异常，生成器先释放
返回值的 heap box，再调用 `RaiseException`，避免 Ruby longjmp 泄漏错误结果。
方法返回 `std::optional<std::string>` 时，生成器把 `std::nullopt` 映射为 Ruby `nil`，
有值时仍按 UTF-8 字符串转换。`URGE::Clipboard.get_text` 在引擎侧将空文本视为无值。
返回 C 字符串用
`rb_enc_str_new(ptr, std::strlen(ptr), rb_utf8_encoding())`。4.0 虽然提供了
`rb_utf8_str_new_cstr` / `rb_enc_str_new_cstr`，但生成器不用它们：前者假定 NUL 结尾，
而 IR 里的 `const char*` 并不保证。

### 网络接口：所有正文都是二进制

`core/network/network.h` 直接标记 `NetworkEvent::GetData()` 与 `Fetch::GetBody()` 为
`URGE_BINDING(Name: "data" / "body", Binary: true)`，无需特殊手写 getter：

| Ruby 接口 | 契约 |
| --- | --- |
| `NetworkEvent#data` | 所有消息正文均为 ASCII-8BIT String；收到文本帧也不解码、不改编码 |
| `WebSocket#send(data)` | 唯一的消息发送接口；按 String 的指针与长度发送二进制帧，不做编码转换 |
| `Fetch#body` | 所有 HTTP 响应正文均为 ASCII-8BIT String，不探测 charset、不自动解码 |
| `Fetch.new` / `Network.fetch` 的 `body` 参数 | 请求正文也是原始字节，保留 NUL 与非 UTF-8 字节 |

`NetworkEvent::Type` 统一为 `OPEN=0`、`MESSAGE=1`、`CLOSE=2`、`ERROR=3`，不再按消息
编码区分事件。旧 `text`、`send_text`、`send_binary` 方法与 `TEXT`、`BINARY` 常量不导出。
`send` 必须恰好接收一个参数；`data` / `body` getter 必须零参数，生成的 `CheckArgc`
同时拒绝少传与多传。字符串转换始终显式传长度，空正文也保持 ASCII-8BIT。

**二进制契约只针对正文，不针对文本元信息**：URL、HTTP 状态文本、响应头、关闭原因、
错误消息等未标记 `Binary` 的返回值仍以 UTF-8 String（或 UTF-8 String 的 Array）提供，
状态码等数值仍是 Integer。调用者需要文本时，应按应用协议或响应头显式选择正文编码，
而不是依赖接口猜测。

窄范围回归：`python -I tools/tests/test_network_bindings.py`。读取真实头文件与现有 IR，
仅在临时目录验证冷生成、旧 getter 增量迁移、字节/mtime 幂等、二进制编码、参数数量、
旧导出移除与手写内容保留；不启动引擎或 Ruby VM，也不替代网络通信集成测试。

### Win32 宏污染（`cruby_utils.h` 顶部的 `#undef`，勿删）

`<windows.h>` 会沿着 `ruby.h` → `ruby/win32.h` → `<winsock2.h>` 进入**每一个**胶水
TU，而它把若干短名字定义成宏。函数式宏会静默改写引擎自己的声明，因为 `core/**/*.h` 是在
`cruby_utils.h` **之后**被解析的：

| 来源 | 宏 | 后果 |
| --- | --- | --- |
| `WinUser.h` | `DrawText` → `DrawTextA` | `core/canvas/bitmap.h` 的 `void Bitmap::DrawText(...)` 变成 `Bitmap::DrawTextA`，引擎从未定义该成员 → 每个 TU 都链到 `urge::Bitmap::DrawTextA`，`LNK2019` |
| `wingdi.h` | `ERROR` → `0` | 目前 `core/` 里唯一的 `ERROR` 在字符串字面量中（`core/common/logger.h` 的 `"[URGE] [ERROR] "`），宏碰不到；但将来任何拼作 `ERROR` 的枚举量会被无声改写 |

因此 `cruby_utils.h` 在**全部 ruby 头之后、第一个 `core/` 头之前** `#undef` 掉这两个宏。
实测方式：编译一个同时包含 `cruby_utils.h` 与 `core/canvas/bitmap.h` 的探针，用 `#ifdef` + `#pragma
message` 打印 —— `DrawText` 确实是宏、`ERROR` 确实是宏，而 `min`/`max` 不是（`minwindef.h`
的那一对在本构建里已被中和）。

新增导出方法前，若方法名与 Win32 宏撞名，先机械核对一遍：把 `core/**/*.h` 的全部标识符与
SDK `um/`、`shared/` 下的 `#define` 取交集。已知可达的冲突只有上表两条。

固定数量参数用 `CheckArgc(argc, N)`：引擎侧方法都以 `-1` 注册（`DefineMethod` 固定传
`-1`），多传参数不会由 VM 报错，必须自己检查。

### 异常桥接：Ruby → C++ → Ruby 三段

每个绑定函数都是一条三段流水线，段与段之间用 `CPP_BEGIN`/`CPP_END` 分开：

```cpp
RB_FUNC(Bitmap_Width) {
  auto* self_obj = GetSelfData<urge::Bitmap>(self);  // 阶段 1：Ruby → C
  CheckArgc(argc, 0);                               //   只有裸数据，可以 raise

  int32_t result = 0;                               //   结果槽，也是裸数据

  CPP_BEGIN {                                       // 阶段 2：纯 C++
    result = self_obj->Width();                     //   不碰任何会 raise 的 API
  } CPP_END;                                        //   唯一的 try/catch

  return LONG2NUM(result);                          // 阶段 3：C++ → Ruby
}
```

三个边界用于保证 Ruby 非局部退出不跨越仍持有 C++ 资源的帧：

| 边界示例 | 帧形态 | 结果 |
| --- | --- | --- |
| A | 完全没有 try/catch，`std::string` 存活时 raise | **trap** |
| B | try 已结束，`std::string` 存活时 raise | **trap** |
| C | raise 在 try 区域内 | **trap** |
| D | 帧内有 try，**无析构局部**，raise 在 try 之后 | 通过 |
| E | 帧内有 try，无析构局部，raise 在 try **之前** | 通过 |
| F | 完整三段式 | 通过 |

A 和 B 说明这条规则和 try/catch 无关：**帧里只要有待析构的局部，raise 就 trap** ——
编译器要为那个析构生成 landing pad，`rb_raise` 的 longjmp 被派发进去。所以阶段 1 和
阶段 3 只能持有裸数据，由此得出参数与返回值的裸化规则：

| C++ 类型 | 阶段 1/3 持有 | 阶段 2 还原 |
| --- | --- | --- |
| `std::string` | 用 `rb_obj_as_string` 转换后的 Ruby `VALUE` | `CopyRubyString(value)` |
| `RefPtr<T>` | `T*`（`CheckObject`），返回值额外持一个守卫引用 | `RefPtr<T>(ptr)` 隐式 AddRef |
| `std::vector<T>` | 原始 `VALUE`（`CheckVectorOf` 先验一遍） | `TakeVectorOf<T>(value)` |
| 标量 / `void` / `const char*` | 同名标量 | 直接传 |

D/E/F 说明 raise 可以在这个帧里 try 的前后，所以**三段同处一个函数就够了**，不需要拆成
两个函数。阶段 2 反而可以持有任意 C++ 对象：它在真正的 EH 区里，析构正常跑。

一句话契约：**阶段 2 里不允许出现任何会 raise 或 longjmp 的调用**。
按既有次序校验 receiver 和对象参数。参数转换可能调用 Ruby，经过这种转换的原生对象在
原生调用前重新获取。字符串转换保留 Ruby `VALUE`，进入原生调用前才复制字节。

#### 拥有型返回值怎么过界

`std::string`、`std::vector<T>` 不能待在阶段 1/3 的帧里，又必须活过阶段 2 的作用域，
所以在阶段 2 里装箱（`new`），阶段 3 用完 `delete`：

```cpp
  std::string* result = nullptr;
  CPP_BEGIN {
    result = new std::string(self_obj->Name());
  } CPP_END;

  return WrapOwnedString(result, false);  // rb_ensure 保证释放结果箱
```

`RefPtr<T>` 不需要箱子：槽里放 `T*`，阶段 2 末尾 `AddRef` 一次当守卫引用，阶段 3 在
`WrapOwnedObject` 中交接。异常时 `rb_ensure` 释放守卫引用；普通构造器使用
`AttachOwnedObject`，在新数据成功安装后释放旧引用。Ruby 包装独占记录，原生
对象只反向缓存该记录的地址；释放时只清除自己的缓存，压缩时更新记录里的 `VALUE`。

`dsize` 用于报告包装和资源的可见大小。底层资源通过 `NativeMemoryUsage` 记录分配压力，
包括 Bitmap、Image、Table、IOStream、动画帧、音频文件、视频转换和缩放缓冲、
GPUBuffer、已交付的 HTTP 响应体和 WebSocket 消息。原生引用在包装对象之后存活时
也继续计入。显式释放和容量变化
更新同一份记录。Ruby 线程在包装交接、相关变更调用和帧边界同步差额给 CRuby，原生
析构函数和工作线程只维护字节计数。

#### 遗留的 `EXC_BEGIN`/`EXC_END`

`EXC_END` 在 catch 体里直接 raise，正是探针 C 的形态。现在只剩 `binding_win32api.cc`
用它（不上 Emscripten），生成代码与 `cruby_main.cc` 都已改成三段式。

`urge::Exception` 的映射表不变：

| `urge::Exception::Type` | Ruby 异常 |
| --- | --- |
| `kExitError` | `SystemExit` |
| `kResetError` | `RGSSReset` |
| `kRGSSError` / `kGPUError` | `RGSSError` |
| `kIOError` | `Errno::ENOENT` |
| `kStreamError` | `IOError` |
| `kInvalidArgument` | `ArgumentError` |
| 其它 | `StandardError` |

`RGSSReset` / `RGSSError` 由 `InitBindings()` 在仍为 `nil` 时定义（`DefineRGSSExceptions`），
使本库自足；宿主若想指定父类，先于 `InitBindings()` 自行定义即可（变量是
`binding::g_reset_exception` / `binding::g_rgss_exception`）。

## 重载与默认参数

有重载或默认参数时，先按精确的 `argc == N` 分支，再在分支内用只覆盖实际参数的
`ParseArgs`；非法数量统一 `rb_raise(rb_eArgError, "%s", "wrong number of arguments")`。
只有一个形态、且该形态没有默认参数的声明，用 `CheckArgc` + 直接 `ParseArgs`。
禁止 `argc >= N`、通配格式（含对默认参数用 `|`）或手工访问 `argv[i]`。

```cpp
RB_FUNC(Bitmap_Blt) {
  auto* self_obj = GetSelfData<urge::Bitmap>(self);

  EXC_BEGIN {
    if (argc == 4) {
      // blt(x, y, src_bitmap, src_rect)
      int x, y;
      VALUE src_bitmap_val, src_rect_val;
      ParseArgs(argc, argv, "iioo", &x, &y, &src_bitmap_val, &src_rect_val);
      self_obj->Blt(x, y,
          GetObject<urge::Bitmap>(src_bitmap_val, kBitmapDataType),
          GetObject<urge::Rect>(src_rect_val, kRectDataType));
    } else if (argc == 5) {
      // blt(x, y, src_bitmap, src_rect, opacity)
      int x, y, opacity;
      VALUE src_bitmap_val, src_rect_val;
      ParseArgs(argc, argv, "iiooi", &x, &y, &src_bitmap_val, &src_rect_val,
          &opacity);
      self_obj->Blt(x, y,
          GetObject<urge::Bitmap>(src_bitmap_val, kBitmapDataType),
          GetObject<urge::Rect>(src_rect_val, kRectDataType), opacity);
    } else {
      rb_raise(rb_eArgError, "%s", "wrong number of arguments");
    }
  }
  EXC_END;
  return Qnil;
}
```

构造函数与 `initialize_copy` 统一以两参形式返回：

```cpp
return SetupSelfData(self, obj.get());
```

`SetupSelfData` 会 `AddRef()`，所以 `obj`（`RefPtr`）在函数返回时析构是安全的。

`arity_map` 在生成期拒绝歧义：若两个重载在同一 `argc` 上都可调用，脚本直接报错退出，
不会产出「按声明顺序碰运气」的代码。

## 初始化函数

```cpp
void InitGraphicsBinding() {
  auto mod = rb_define_module("Graphics");
  DefineModuleFunction(mod, "update", Graphics_Update);
  ...
}

void InitBitmapBinding() {
  auto parent = rb_const_get(rb_cObject, rb_intern("Disposable"));
  auto klass = rb_define_class("Bitmap", parent);
  rb_define_alloc_func(klass, ClassAllocate<&kBitmapDataType>);

  DefineMethod(klass, "initialize", Bitmap_initialize);          // 实例方法
  DefineClassMethod(klass, "exist", Font_Exist);                 // 类方法
  DefineModuleFunction(mod, "update", Graphics_Update);          // 模块函数
}
```

`InitBindings()` 按继承拓扑顺序调用各 `Init*Binding()`，顺序即 `gen_api_json.py` 的
`CLASS_ORDER`（去掉模块）：

```
Disposable → Node → Bitmap → Color → Font → Image → Plane → Rect → Sprite
→ Table → Tone → Vector2 → Vector3 → Vector4 → Viewport → WindowVX → WindowXP
```

CRuby 要求父类先于子类被定义，所以这个顺序是有约束的。**`gen_api_json.py` 在排序后会
自查一遍**（`check_base_order`）：若某个导出类的基类也是导出类、却排在它之后，直接
`SystemExit` 报错并指出该把谁加在哪：

```
gen_api_json: 'Plane' derives from 'Node' but is registered first (position 5 vs 16).
  Add 'Plane' to CLASS_ORDER after 'Node' in bind\gen_api_json.py.
```

没有这道检查时，漏登记的类不会报错也不会丢——它只是被按名字追加到末尾，于是可能排在基类
之前，然后在 `RB_DEF_TYPE` 时崩掉，离原因很远。

要求 `ruby_init()` 已运行；重复调用会重定义类，因此只调用一次。

## `std::vector<T>` 的封送（数组参数、返回值与属性）

`std::vector<T>` 在 Ruby 侧一律是**元素的 Array**（`Array<Integer>` / `Array<Float>` /
`Array<String>`），方法参数、构造函数参数、返回值、`ATTR` 属性四种位置都支持。
`is_bindable_type` 因此不查 `SCALAR_TYPE_FORMAT`，而要求元素在 `VECTOR_ELEMENTS` 里有条目：
**没有元素编解码器的 `std::vector` 就是内部类型**，照样记进 `meta.skipped`
（`std::vector<RefPtr<T>>`、嵌套的 vector 都走这条路）。

支持的元素 = 胶水侧有 `VectorCodec` 特化的那些。加一个元素要**三处一起改**：
`cruby_utils.h` 的 `VectorCodec`、`gen_api_json.py::VECTOR_ELEMENTS`、
`generate_binding.py::VECTOR_ELEMENTS`（后两张是镜像表，刻意不互相 import：生成器只读 IR）。

```cpp
DEFINE_VECTOR_CODEC(int32_t, NUM2INT(value), INT2NUM(value));
```

| 位置 | 生成物 |
| --- | --- |
| 参数 | `ParseArgs(..., "o", &data_val)` 收下整个 Array，再 `GetVectorOf<int32_t>(data_val)` |
| 返回 | `WrapVectorOf<int32_t>(...)` |
| 属性 | `BINDING_ATTR_VECTOR(Class, urge::Class, Name, int32_t)`；`static ATTR` 用 `BINDING_CLASS_ATTR_VECTOR` |

几个刻意的取舍：

- **`int` / `unsigned int` 归到 `int32_t` / `uint32_t`**：本引擎的目标平台上它们是同一类型，
  而 C++ 侧每种元素只留一个特化（`std::vector<int>` 就是 `std::vector<int32_t>`），
  两张表各写一份会撞成重复定义。
- **不收录 `bool`**：`std::vector<bool>` 是位打包容器，元素是代理引用而不是 `bool`，
  不是可互换的容器。
- **`std::string` 不是普通的数字元素**：它额外允许**裸 String** 顶替单元素数组，并且把
  「容器错」和「元素错」分成两条消息（`expected Array or String` / `expected String elements`）。
  这两条行为在 `GetVectorOf<std::string>` 的显式特化里，`Font#name` 依赖它们。
- **属性宏的读取放在 `EXC_BEGIN` 之前**：`GetVectorOf` 用 `rb_raise` 报错，longjmp 会跳过 C++
  析构。参数位置的读取由生成器直接内联进调用表达式（与既有的 `std::vector<std::string>`
  写法一致），因此报错路径上可能漏掉一个 vector 的堆缓冲——错误路径上的既有行为，未改动。

## 属性与 Marshal

属性宏按类型选择（前缀 `BINDING_ATTR` 为实例、`BINDING_CLASS_ATTR` 为 `static ATTR`）：

| C++ 属性类型 | 宏 |
| --- | --- |
| 整数（`int8/16/32`、`uint*`、`int64`、`uint64`） | `BINDING_ATTR_INT_TYPED(Class, urge::Class, Name, CppType)` |
| `float` / `double` | `BINDING_ATTR_FLOAT` |
| `bool` | `BINDING_ATTR_BOOL` |
| `std::vector<T>` | `BINDING_ATTR_VECTOR`（元素类型，见上一节） |
| `RefPtr<Obj>` | 见下 |

整数 ATTR 的结果槽与 setter 值都使用声明的 C++ 类型，不再统一为 `int32_t`。
getter 用 `WrapConstant` 保留符号与位宽；setter 在 Ruby 边界调用 `CheckInteger<T>`，
接受隐式整数转换（`to_int`），按 `numeric_limits<T>` 拒绝越界（`RangeError`）。
unsigned 明确拒绝负数（含负浮点输入），不使用 `NUM2ULL` 的负数回绕行为；因此
`uint32_t` 的 `0xffffffff`、`uint64_t` 的 `1 << 63` 与 `0xffffffffffffffff` 都合法。
`static ATTR` 用 `BINDING_CLASS_ATTR_INT_TYPED`；`ATTR_EXC` 在宏后加 `_EXC`，两个组合
同时支持。旧三参 `*_INT` 宏仍兼容，但从 C++ accessor 的 `optional::value_type` 推导
真实类型。模块整数 ATTR 的 setter 也使用同一范围检查；普通方法参数规则不在此变更内。

`URGE_BINDING(ReadOnly: true)` 可与 `Name` 组合，令 ATTR 只导出 getter；IR 属性增加
`"readonly": true` 并记录 `"setter": null`。不标记时仍为原来的读写对。适用于实例、
静态、模块属性及 `ATTR_EXC`；整数用 `*_INT_TYPED_GET[_EXC]`，其它类型用常规结果
编解码器生成独立 getter。**不生成 setter 函数体，也不注册 `name=`**，只限制 Ruby
导出面，不改变 C++ 的 ATTR 签名。模块 IR 只保留 getter 函数条目（同样带 readonly），
不产生 setter 条目。

窄范围回归：`python -I tools/tests/test_binding_attributes.py`。所有生成物均在临时目录；
代码生成检查只读导出、二进制编码与重跑保留，另有 C++17 编译器时编译实际 typed 宏，
用最小 Ruby API 替身检查整数边界（不运行真实引擎/VM）。常量回归仍由
`test_binding_constants.py` 独立负责。

`RefPtr<Obj>` 按**目标类是否可 Marshal** 选择：

- 支持 Marshal 的值对象使用 `BINDING_ATTR_OBJECT`。可共享的 `Bitmap` 和 `Image`
  保留引用缓存，确保读取时能取回原来的 Ruby 包装对象。
- 否则 → `BINDING_ATTR_OBJECT_REF`（包装对象缓存在 `@_<name>` 实例变量里，重复读取
  返回同一个 Ruby 对象，`equal?` 成立）
- 随 `dispose` 失效的引用在生成器的 `DISPOSABLE_ATTRIBUTES` 中列出，例如
  `Plane#bitmap`、`Node#parent` 和 `Window#contents`。这些属性使用
  `BINDING_DISPOSABLE_ATTR_OBJECT_REF`，缓存在当前原生包装记录里。具体类型的
  GC 回调负责标记和压缩时的更新，包括继承的属性。释放时清空缓存，重新初始化时
  换用新记录，即使 Ruby 对象被冻结也能释放缓存。
- `Sprite#bitmap` 和 Tilemap 的 `autotiles`、`bitmaps` 代理在释放后仍可读取，
  因此继续保留对应的 Ruby 引用。释放一个对象时不主动销毁其他对象共享的资源。

例如 `Sprite#src_rect`、`Plane#color` 和 `Viewport#tone` 使用 `BINDING_ATTR_OBJECT`，
`Bitmap#font` 和 `Node#position` 使用 `BINDING_ATTR_OBJECT_REF`。

导出区同时声明 `MARSHAL_DUMP`（或 `MARSHAL_DUMP_EXC`）和 `MARSHAL_LOAD` 的类
生成 `_dump` 实例方法与 `_load` 类方法：

```cpp
RB_FUNC(Class__dump) {
  auto* self_obj = GetSelfData<urge::Class>(self);

  EXC_BEGIN {
    std::string result =
        urge::Class::MarshalDump(urge::RefPtr<urge::Class>(self_obj));
    return rb_str_new(result.data(), static_cast<long>(result.size()));
  }
  EXC_END;
  return Qnil;
}

RB_FUNC(Class__load) {
  std::string data;
  ParseArgs(argc, argv, "s", &data);

  EXC_BEGIN {
    VALUE obj = rb_obj_alloc(self);
    auto ptr = urge::Class::MarshalLoad(data);
    return SetupSelfData(obj, ptr.get());
  }
  EXC_END;
  return Qnil;
}
```

默认通过 `DefineMethod` 和 `DefineClassMethod` 注册这两个方法。
`MARSHAL_DUMP_EXC` 让 `MarshalDump` 接收 `URGE_EXCEPT`，可报告读回或编码错误。
`URGE_BINDING(Binary : true)` 让 `_dump` 返回 ASCII-8BIT 字符串。

`Image` 沿用 `to_dump` 和 `from_dump` 的 PNG 格式。`Bitmap` 通过 C++ 的
`ToImage` 和 `FromImage` 调用同一套编解码，只保存尺寸和像素。字体、采样器和
脚本实例变量不写入位图数据。`InitBitmapBindingAppend` 通过前置模块保留
`Bitmap#_dump` 和 `Bitmap._load`，脚本可重新定义同名方法。内置 CRuby 按分配器
识别 Bitmap 及其子类，直接调用注册的 C 函数，避免单例方法或优先级更高的
`marshal_dump` 改变存档格式。其他类保持 Ruby 的常规分派。

### 值相等（`KLASS_EQUAL`）

`KLASS_EQUAL(ty)`（`core/common/definition.h`）是一个**标记**，不是普通方法声明：它背后只有
一个 C++ `operator==`，却要对应三个 Ruby 名。声明里没有生成器能直接调用的 C++ 函数名
（`operator==` 既不能拼成 `RB_FUNC` 符号，`camel_to_snake` 也只会得到垃圾），所以
`gen_api_json.py` 单独识别它，IR 里只留 `"equal": true`，由
`generate_binding.py` 的 `emit_equal()` 生成一个函数、注册三个名字：

```cpp
RB_FUNC(Class__equal) {
  auto* self_obj = GetSelfData<urge::Class>(self);
  VALUE other = Qnil;
  ParseArgs(argc, argv, "o", &other);

  if (!rb_typeddata_is_kind_of(other, &kClassDataType))
    return Qfalse;

  auto* other_obj = GetSelfData<urge::Class>(other);
  EXC_BEGIN {
    return *self_obj == *other_obj ? Qtrue : Qfalse;
  }
  EXC_END;
  return Qfalse;
}
```

- 注册为 `==`、`eql?`、`===` 三个名字（同一个函数），语义都是**值相等**；
- 类型不符返回 `false` 而不是抛 `TypeError` —— `==` 的约定是"回答"，不是"报错"；
- C++ 侧只声明 `operator==` / `operator!=`，比较体写在类自己的 `.cc` 里
  （`KLASS_EQUAL_DEF(ty) { ... }`），因为只有类知道它的载荷怎么比：
  `Rect` 比 `RectI`，`Color` / `Tone` 逐分量比 `glm::vec4`；
- 没有这个标记的类保留 Ruby 默认的同一性比较。

### 模块属性

模块属性（`Graphics.frame_rate` / `frame_count` / `brightness`）走单例：
读 `urge::Graphics::Get().Attr_FrameRate()`，写 `Attr_FrameRate(value)`。读取要解引用
`std::optional`（`(*...())`），写法与实例属性宏一致；两个方向都注册成 module function
（`frame_rate` / `frame_rate=`）。

## 拷贝构造

C++ 声明拷贝构造（`Class(RefPtr<Class>)`）时绑定为 `initialize_copy`（Ruby 的
`dup`/`clone`）：

```cpp
RB_FUNC(Class_initialize_copy) {
  VALUE other;
  ParseArgs(argc, argv, "o", &other);

  urge::RefPtr<urge::Class> obj = nullptr;
  EXC_BEGIN {
    auto other_obj = GetObject<urge::Class>(other, kClassDataType);
    obj = urge::MakeRefCounted<urge::Class>(other_obj);
  }
  EXC_END;

  return SetupSelfData(self, obj.get());
}
```

适用于 `Bitmap`、`Rect`、`Color`、`Tone`、`Vector2/3/4`、`Font`、`Table`。

## 模块绑定

`Graphics`、`Input` 是 `Singleton` 类，不定义 Ruby 类而是模块，方法通过
`DefineModuleFunction` 注册，函数体用 `urge::X::Get()` 取单例。这两个头文件不声明
`RB_DECL_TYPE`：

```cpp
RB_FUNC(Input_Update) {
  EXC_BEGIN {
    CheckArgc(argc, 0);
    urge::Input::Get().Update();
  }
  EXC_END;
  return Qnil;
}
```

## 枚举常量（`URGE_BINDING()` 标记的 `enum`）

`URGE_BINDING()` 标记在类体内的 `enum` 上时，每个枚举项导出一个 Ruby 常量，名字是
C++ 名的 SCREAMING_SNAKE（`MapRead` → `MAP_READ`，`OpenState` → `OPEN_STATE`）。
常量注册到类（`klass`）或模块（`mod`）上，与声明它的类/模块一致：

```cpp
URGE_BINDING()
class GPU : public Singleton<GPU> {
 public:
  URGE_BINDING()
  enum MapMode { MapRead = 1, MapWrite = 2 };
  ...
};
```

```ruby
GPU::MAP_READ | GPU::MAP_WRITE   # => 3
```

- **值取自 C++ 侧**，隐式后继不需要 Python 求值。非作用域枚举的 `cpp_name` 是
  `MapRead`；`enum class` / `enum struct` 必须保留枚举作用域，例如
  `ClearFlag::ClearColor` → `urge::Camera3D::ClearFlag::ClearColor`。
  `WrapConstant` 根据实际 C++ 类型保留整数的位宽与符号，不经 Windows 的 32 位 `long`。
- 标记只作用于紧跟的声明；只有公开且带标记的枚举导出，私有/受保护或未标记的枚举不进 IR。
  `Force32`、`Count` 及以这些名称结尾的哨兵不导出（即使另加 `Name`）。
- 枚举项可单独用 `URGE_BINDING(Name : "OPEN") OpenState = 1` 保留旧 Ruby 名；没有覆盖时
  去掉 C++ 约定的 `k` 前缀再转 SCREAMING_SNAKE（`kTranslation` → `TRANSLATION`）。
  同一类/模块里重复的 Ruby 常量名会使生成失败，避免后注册值静默覆盖前值。
- 公开且带标记的整数 `static constexpr` 也进入同一 `constants` 列表，例如
  `Touch::kMaxFingers` → `Touch::MAX_FINGERS`。不自动导出内部容量、私有字段或其它常量类型。
- `NetworkEvent`、`WebSocket`、`Mouse`、`Input` 的常量已迁入标记声明，冷生成与增量生成一致；
  旧手写常量注册已移除。`NetworkEvent#data` 与 `Fetch#body` 也已通过 `Binary: true`
  生成，旧正文手写 helper 按下面的窄范围规则迁移。
- 窄范围回归：`python -I tools/tests/test_binding_constants.py`；加 `--ruby-checks` 可输出
  真实 Ruby VM 的纯常量断言，不包含网络通信测试。

## `URGE_BINDING` 导出标记

```cpp
URGE_BINDING()
class Sprite : public Node {
 public:
  URGE_BINDING()
  Sprite(RefPtr<Viewport> viewport = nullptr);
  Sprite();                      // 无标记 → 不导出到 Ruby

  URGE_BINDING()
  void Flash(RefPtr<Color> color, int32_t duration);

  URGE_BINDING(Name : "rect")    // 导出 + 改名为 rect
  RefPtr<Rect> GetRect();
};
```

- 宏本身在 `core/common/definition.h` 里展开为空，只在扫描期有意义。
- `URGE_BINDING()` 是**导出标记**：它把紧跟其后的那一条声明（或类）导出到 Ruby。
  没有标记的声明留在引擎内部。类与成员各标各的，类没有标记则整类不进入 IR。
- 空注解体与带 `Name : "..."` 的注解体都是导出标记；后者额外把 C++ 名映射成
  驼峰→下划线规则得不到的 Ruby 名（`Table#[]` / `#[]=`）。
- 析构函数可以标记，但只为文档而导出：Ruby 侧不注册它，释放走 typed data 的
  `Release`。
- 带标记的声明仍走常规的签名分析（重载、默认参数照常）；含内部 C++ 类型的声明
  记入 `unsupported`。

## 特殊绑定：生成器覆盖项 + 手写区

签名描述不了的 Ruby 侧行为集中放在 `generate_binding.py` 里，而不是让每次生成
都去猜：

| 覆盖项 | 内容 |
| --- | --- |
| `TABLE_MANUAL` | `Table#[]` / `#[]=` 的手写实现（写进 `binding_table.cc` 的手写区） |
| `EXTRA_INIT_CALLS` | 追加到 `Init*Binding()` 末尾的语句（如 `Video` → `DefineVideoPlayerInfo(klass);`）；网络正文不再有追加注册 |
| `EXTRA_INIT_BINDING_CALLS` | 追加到**全局** `InitBindings()` 末尾的语句，用于 IR 里根本没有条目的绑定（`Win32API` → `InitWin32APIBinding();`） |
| `HANDWRITTEN_SEED` | 新文件首次生成时播种的手写区内容 |

命名**不在**这里 —— 它只有「注解 + snake_case」两条规则，见下节。

### 生成物分块

每个 `.cc` 固定分成下面的生成区与手写区，重跑时替换两块 `GENERATED`；手写区逐字保留，
仅已知旧网络正文 helper 的迁移有下面明确限定的例外：

```cpp
// --- GENERATED INCLUDES BEGIN ---   ← 每次重写
// --- GENERATED INCLUDES END ---
// --- HANDWRITTEN INCLUDES BEGIN --- ← 逐字保留
// --- HANDWRITTEN INCLUDES END ---
namespace binding {
// --- HANDWRITTEN BEGIN ---          ← 逐字保留
// --- HANDWRITTEN END ---
// --- GENERATED BEGIN ---            ← 每次重写
// --- GENERATED END ---
// --- HANDWRITTEN INIT BEGIN ---     ← 逐字保留
// --- HANDWRITTEN INIT END ---
}  // namespace binding
```

`binding_*.h` 每次整体重写（无手写区）；`binding_init.{h,cc}` 同规则。

### 尾部手写区：`HANDWRITTEN INIT`

`HANDWRITTEN` 块位于生成区**之前**（否则生成区引用不到它的符号），因此它**够不到
`Init*Binding()` 的函数体**——而「注册一个 IR 描述不了的类」「注册方法名与 C++ 签名不一致的
方法」恰恰要在初始化器内部做。

解决办法是第三块手写区 `HANDWRITTEN INIT`，它在生成区**之后**，装的是
`Init<Class>BindingAppend(VALUE klass)` 的**定义**；生成器则在 `Init*Binding()` 末尾
自动补一行调用：

```cpp
// GENERATED 区内
void InitTilemapVXBindingAppend(VALUE klass);   // 前置声明

void InitTilemapVXBinding() {
  auto klass = rb_define_class("TilemapVX", parent);
  ...
  InitTilemapVXBindingAppend(klass);            // 恒有，末尾
}

// GENERATED 区后
// --- HANDWRITTEN INIT BEGIN ---
void InitTilemapVXBindingAppend(VALUE klass) {
  auto proxy = rb_define_class("TilemapBitmapArray", rb_cObject);
  DefineMethod(proxy, "[]",  TilemapBitmaps_Get);
  DefineMethod(klass, "bitmaps", Tilemap_GetBitmaps);
}
// --- HANDWRITTEN INIT END ---
```

要点：

- 生成器**总是**发出 `Init*BindingAppend` 的前置声明与调用，与是否填写无关。
- 块为空时生成器写回一份默认空函数体（`(void)klass;`），所以任何文件都能单独编译通过；
  想恢复默认就把块清空重跑，**不要**手删。
- `klass` 是初始化器刚建好的类（模块路径下是 `mod`），注册方法、定义代理类都用它。
- 该块在文件里位于 `Init*Binding()` **之后**，所以它引用的函数必须是已声明或已定义的——
  手写函数放 `HANDWRITTEN` 块（在前）即可，符号顺序天然正确。
- 旧生成物没有这对标记时，生成器会在 `}  // namespace binding` 前补上，无需手工迁移。
因此「手写实现 + 生成注册」是安全的：手写区在文件里位于生成区之前，生成区引用它
（如 `InitTableBinding()` 里的 `Table_Get`）时符号已被声明。**不要**把需要跨文件使用
的东西放手动区——手写内容只出现在它自己的翻译单元里，跨文件请加进 `*_INCLUDES` 区
（同样逐字保留）或提到 `cruby_utils.h`。

### 旧网络正文 helper 的增量迁移

`NetworkEvent_Data` / `DefineNetworkEventData` 与 `Fetch_Body` / `DefineFetchBody`
曾经在 `HANDWRITTEN` 中调用未导出的 `data()` / `body()` 内部访问器。现在这些 C++
访问器已被 `GetData()` / `GetBody()` 替代，仅删除种子或追加注册还不够：已有手写区会
逐字保留，旧函数即使不再注册也会导致编译失败。

因此生成器只在**来源头文件、输出文件名及新 binary getter 的 IR 签名全部匹配**时，
识别并删除这两组已知 helper：旧种子的直接引用实现，以及后来增量生成物中的
指针/长度实现（包含其零参数检查版本）。函数体按白名单核对，允许空白排版差异；
只删除匹配的函数、其已知相邻说明注释及完整的旧注册语句。`HANDWRITTEN INIT` 中的
旧注册也按同一规则移除，周围函数、其它手写实现和 `HANDWRITTEN INCLUDES` 均不清空。
迁移后的正文 getter 完全来自 GENERATED 区，冷生成与未定制的旧生成物迁移结果一致。

若旧 helper 被定制、或其它手写代码仍引用它，生成器报 `migrate it manually`，
**不重写该 `.cc` 文件**，而不是猜测修改意图或静默丢弃补丁。需要将补丁手动迁移到
新 getter/初始化器；其它类的手写种子与覆盖项不受影响。此迁移不是通用的手写区擦除
机制，也不会改写尚未导出新 binary getter 的旧 IR。

### 当前手写项

`Table#[]` / `#[]=`：Ruby 按 `(x[, y[, z]], value)` 传参，而 `Table::Set` 的签名是
`Set(value, x, y, z)`，参数需要重排；越界读返回 `nil`、越界写忽略。`Table::Get` 返回
`int16_t`，用 `INT2NUM`。

`Input` 的键常量来自 `core/input/input.h` 中带标记的 `Input::Key` 枚举；
`urge::kKeyboardBindings` 引用同一枚举值供原生输入逻辑使用，不再手写 Ruby 常量注册。

## 命名映射规则

只有两条，优先级从高到低：

1. **头文件标记** `URGE_BINDING(Name : "...")`，见上一节。机械规则给不出的名字
   一律在这里写明。
2. **`camel_to_snake`**，其余全部按它解析。缩写按常规处理：
   `StretchBlt`→`stretch_blt`、`DrawText`→`draw_text`、`OX`→`ox`、`BGMPlay`→`bgm_play`。

**没有覆盖表。** `gen_api_json.py` 里原有的 `METHOD_NAME_OVERRIDES` /
`ATTR_NAME_OVERRIDES` 已删除：**C++ 名怎么拼，Ruby 名就怎么来**。想让 Ruby 名好看就
直接把 C++ 名改成那样（`GetWidth` → `Width`、`XSize` → `Xsize`、`FadeIn` → `Fadein`）；
改不了、或机械规则给不出的（`[]`、`exist?`、`press?`、`rect`）才写注解。
少一层间接的好处是重命名时不会留下对不上的表项 —— 删表前后 36 个生成物逐字节一致，
就是因为那些表项早已被注解遮蔽。

结构槽位与上面两条并列，不是"函数命名"：

- 构造函数 → `initialize`、拷贝构造 → `initialize_copy`；
- `MARSHAL_DUMP` 或 `MARSHAL_DUMP_EXC` 与 `MARSHAL_LOAD` → `_dump`/`_load`；
- `KLASS_EQUAL` → `==` / `eql?` / `===`（一个函数注册三个名字）；
- `ATTR(type, name)` → `name` 与 `name=`（写入侧 `name=`）。

### 现行名字一览

| C++ 名 | Ruby 名 | 依据 |
| --- | --- | --- |
| `Bitmap::Width` / `Graphics::Width` / `Sprite::Width` | `width` | `camel_to_snake` |
| 同上 `Height` | `height` | `camel_to_snake` |
| `Graphics::Fadein` / `Fadeout` | `fadein` / `fadeout` | `camel_to_snake` |
| `Table::Xsize`/`Ysize`/`Zsize` | `xsize`/`ysize`/`zsize` | `camel_to_snake` |
| `Bitmap::GetPixel` / `SetPixel` | `get_pixel` / `set_pixel` | `camel_to_snake` |
| `Input::GetKeyName` | `get_key_name` | `camel_to_snake` |
| `Font::Existed` | `exist?` | 注解 |
| `Bitmap::GetRect` | `rect` | 注解 |
| `Disposable::IsDisposed` | `disposed?` | 注解 |
| `Input::Pressed`/`Triggered`/`Repeated` | `press?`/`trigger?`/`repeat?` | 注解 |
| `Input::KeyPressed`/`KeyTriggered`/`KeyRepeated` | `key_press?`/`key_trigger?`/`key_repeat?` | 注解 |
| `Table::Get`/`Set` | `[]`/`[]=` | 注解 |

注意 `IsDisposed` 的机械结果是 `is_disposed`、`KeyPressed` 是 `key_pressed` ——
它们之所以是 `disposed?` / `key_press?`，**只因为头文件上有注解**。注解是唯一生效
路径，删掉它名字就会退回机械结果。

`camel_to_snake` 在 `gen_api_json.py` 与 `generate_binding.py`（后者只用于生成文件名
`binding_<name>.cc`）各有一份实现，已用 121 个名字比对等价；改一个务必同步另一个。

新导出 `Input::GetKeyName` 属于默认规则的结果，即 `get_key_name`（未加注解）。

## IR schema（`bind/api_reference.json`）

```json
{
  "meta":    { "title", "generator", "rules", "generated_at", "source_headers", "skipped" },
  "modules": [ /* Graphics / Input */ ],
  "classes": [ /* 15 个导出类，按 CLASS_ORDER */ ],
  "aliases": []
}
```

class / module 条目字段：

| 字段 | 含义 |
| --- | --- |
| `kind` | `class` / `module` |
| `cpp_name` | C++ 类名，同时是 Ruby 类名 |
| `cpp_parent` | C++ 基类（模板参数已剥离，如 `Singleton`） |
| `ruby_superclass` | `rb_define_class` 第二参数（`Disposable`/`Node`/`Object`）；模块为 `null` |
| `header` / `export` | 来源头文件与标记行区间 `core/x.h:beg-end` |
| `constructors` | `initialize` 每个重载的参数（`name`/`type`/`default`） |
| `initialize_copy` | 拷贝构造 `Class(RefPtr<Class>)` → `initialize_copy` |
| `instance_methods` / `class_methods` | 实例/类方法（`static`），含 `return` 与 `params` |
| `attributes` / `class_attributes` | `ATTR(...)` / `static ATTR(...)` → 读写对；ReadOnly 时 `readonly: true`、`setter: null` |
| `data_attributes` | 公开数据成员按同一规则生成读写对（urge 的头文件里没有这类声明） |
| `constants` | 带标记的公开 `enum` 枚举项/整数 `static constexpr` → `{name, cpp_name, value}`；作用域枚举的 `cpp_name` 包含枚举名，注册成类/模块常量 |
| `marshal` | `dump` 和 `load` 都为 `true` 才生成 `_dump`/`_load`，可选 `dump_has_exception` 和 `binary` |
| `index` | `URGE_BINDING(Name:)` 标出的 `{get, set}`（`Table#[]`/`#[]=`） |
| `functions` | 模块函数；属性读写对是两条 `attr: true` 条目，带 `setter` 与 `attr_value_type` |
| `unsupported` | 被跳过的声明及原因（内部参数类型等） |
| `export` | 见上 |

`gen_api_json.py` **只读**头文件，不修改任何文件。

## 生成后检查

生成后必须检查：

- 每个导出声明都有对应实现和注册；每个重载/默认参数的数量分支完整。
- 每个类（含叶子类）都注册了 `rb_define_alloc_func`。
- 属性宏选择符合上文规则；`_dump`/`_load` 已为 `Bitmap`、`Image`、`Color`、`Rect`、`Table` 和 `Tone` 生成。
- 对比每个 `binding_*.cc` 中 `DefineMethod`/`DefineClassMethod`/`DefineModuleFunction`
  的注册名，确保全部出现在 JSON 中；任何注册名缺失或多余都说明扫描规则或命名映射
  需要同步更新。
- 生成物行宽 ≤ 80，且保持 CRLF（两个生成脚本都以 `newline="\r\n"` 写文件）。
  `bind/` 里唯一的例外是 `viewer/api_embed.js`，`viewer.py` 以 `newline="\n"` 写它；
  手写文件（`Bindgen.md`、`cruby_utils.*`、`*.py`）本来就是 LF，别去"统一"。
- 绑定目标 `urge-binding` 能编译（零错误、零告警）。
- `gen_api_json.py` 的 `check_base_order` 没报错（配置期会自己跑一遍）。
- 没有残留生成物：`bind/` 下每个 `binding_<name>.{h,cc}` 都对应 IR 里的一个条目。
  配置期会自动清理（见「残留文件清理」），手动跑过生成器的话留意它的
  `removed …` 输出。
- 用 `python bind/viewer/viewer.py stats` 复核一遍计数：`unsupported` 数量应与
  `meta.skipped` 一致，`module attribute` 数量应为模块属性读写对的一半。

生成器不得修改 `core/`、公共 API 或无关文件。

## 修改流程

改动任一导出声明时须同步：

1. 在 `core/**/*.h` 的类与声明前加 `URGE_BINDING()` 标记（改名再加 `Name : "..."`）；
2. **新增导出类时**：把类名加进 `gen_api_json.py` 的 `CLASS_ORDER`（排在它基类之后）。
   不登记也能导出，但会被排到列表末尾，可能落在基类**之前**，而注册顺序要求派生类在后。
   漏登记现在会被 `check_base_order` 直接拦下（见上文 `CLASS_ORDER` 说明），
   不必等到运行时才发现。若这个类是 `Singleton<T>` 子类，还要加进同文件的
   `MODULE_CLASSES` —— 见下面第 3 条；
3. **若改了 C++ 方法名，先改完 `core/` 和 `app/` 里的全部调用点**——绑定依赖
   `urge-core`，`core/` 编不过就看不到绑定自己的错误。快速自检：
   `grep -rn 'OldName' core/ app/` 必须为空；
4. `cmake -S . -B build`。配置期会自动把 IR 和胶水推到最新（见「自动生成」），
   不需要手动跑两个生成器；新类生成的 `binding_<name>.cc` 同一次配置就进构建；
5. **删除某个类、或不再导出它时**：去掉它的 `URGE_BINDING()` 标记（连同类体），再跑同样那一步
   `cmake -S . -B build` —— 它的 `binding_<name>.{h,cc}` 会在这次配置里被自动删除，
   见「残留文件清理」。别手动 `rm`：手删只能解决文件本身，而且漏删时构建会失败在一个
   你没编辑过的文件上；另外**未被 git 跟踪的生成物删掉不可恢复**，先确认那对文件里没有
   你想要的手写代码；
6. **手写区不会跟着重命名走**。`binding_table.cc` / `binding_input.cc` 的
   HANDWRITTEN 块逐字保留，所以只要手写块调用过被改名的方法，就必须同时改
   `generate_binding.py` 的 `HANDWRITTEN_SEED` **和**已存在生成物里的那一块；
   更稳的做法是删掉该 `.cc` 再跑一次生成器（文件缺失时它用种子重建）。
   自检：`grep -c 'OldName' bind/binding_*.cc` 必须为 0；
7. 编译 `urge-binding`，然后做一次上文「生成后检查」；
8. 重跑 `python bind/viewer/viewer.py embed`，否则 `file://` 打开的查看器
   还在用旧快照。

签名描述不了的新行为（参数重排、额外常量、非常规注册）加进 `generate_binding.py`
的覆盖项，**不要**直接改生成物——GENERATED 块会被下一次运行覆盖。名字不在此列：
改 C++ 名或加一条 `URGE_BINDING()` 标记即可，没有需要同步的命名表。

### `Singleton<T>` 必须是模块，不能是类

绑定有两种形态，选错会编译失败而不是静默出错：

- **模块**（`MODULE_CLASSES`）：靠 `Ty::Get()` 取单例，不产生 Ruby 对象。
- **类**：走 `RB_DEF_TYPE` / `SetupSelfData`，模板里要求 `Release()` 与 `AddRef()`。

`Singleton<T>`（`core/common/object.h`）两者都没有，所以它必须列进 `MODULE_CLASSES`。
漏掉的症状是 `urge-binding` 报 `C2039: "Release": 不是 "urge::X" 的成员`，指在
`cruby_utils.h` 的 `ReleaseDataType` / `SetupSelfData` 上，与出错的那个类看起来
没有关系。现有模块：`Graphics`、`Input`、`Audio`、`Mouse`、`Network`、`Config`。


## 与 lime 的差异

以 `rgssproj/lime/binding/core/` 为参考移植，已知差异：

| 方面 | lime | urge |
| --- | --- | --- |
| 命名空间 | `lime::` | `urge::` |
| 单例取值 | `lime::X::Instance()` | `urge::X::Get()` |
| 属性声明 | 裸 `ATTR(ty, name);` | `ATTR(ty, name) { ... }` 带内联函数体，常带 `virtual` |
| `RB_DEF_TYPE` 释放 | `ReleaseDataType<lime::Klass>` | 同（`urge::RefCounted::Release`） |
| 异常类型 | 独立枚举 | `urge::Exception::Type`，多了 `kGPUError`（并入 `RGSSError`） |
| 导出语法 | 无注解 | 类与成员前加 `URGE_BINDING()`（可带 `Name : "..."` 改名），只作用于紧邻的那条 |
| 命名 | 覆盖表（脚本内的旧名 → Ruby 名映射） | **无覆盖表**：`camel_to_snake` + 注解，C++ 名直接决定 Ruby 名 |
| 属性宏族 | 无 VECTOR / 多数 CLASS_ATTR_* | 新增 `BINDING_ATTR_{INT,FLOAT,BOOL,VECTOR,OBJECT}`、`BINDING_CLASS_ATTR_{INT,FLOAT,BOOL,VECTOR,OBJECT}` |
| 参数检查 | 固定数量方法不检查 | 统一 `CheckArgc`（方法以 `-1` 注册） |
| 异常包裹 | 视情况 | 每个函数体统一 `EXC_BEGIN`/`EXC_END` |
| 类集合 | `ViewportChild`/`Effect`/`Tilemap`/`Window` 等 | `Node` 为通用 3D 节点基类，无 `ViewportChild`/`Effect`/`Tilemap` |
| 入口点 | `binding/cruby_main.cc` 自带 `main` | 本目录只产静态库，入口点归宿主 |
| CRuby 版本 | `3rdparty/ruby-193` | `third_party/ruby`（4.0.0，CMake 构建） |
