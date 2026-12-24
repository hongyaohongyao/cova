# Cova syntax and code generation · 语法与生成规则

[Run the examples / 复现](../examples/language/README.md) · [Generated files / 生成结果](generated.md) · [SDK](../sdk) · [Architecture](ARCHITECTURE.md)

## Follow one declaration · 从一个方法开始

Read [Counter.cova](../examples/language/src/cova/Counter.cova) alongside [the actual output](generated.md#counter).
Write the body in the class. The public header pulls in the class definition, which declares
`int advance(int cap);`. The implementation defines `demo::Counter::advance` with a trailing return type.
The source location in `#line` points the C++ compiler back to your method.
The [native caller](../examples/language/src/cpp/main.cpp) advances twice with a cap of 3 and checks for 2 and 3.

类和实现写在同一份源文件中。调用方包含 `<Counter.hpp>`，不要依赖内部的 `detail/` 路径。
改动方法时编辑源文件，重新转译。构建脚本按实际输出清单编译，不能假设每个输入都有同名 CPP。

| Source | Destination | Visibility |
| --- | --- | --- |
| `src/cova/a/B.cova` | `include/a/B.hpp`, `include/a/B.fwd.hpp`, optional `src/a/B.cpp` | Include `<a/B.hpp>` for the complete public API |
| Normal includes and namespace imports | Public headers | Also visible to callers |
| Template bodies and header-defined inline functions | Headers | Their dependencies must be visible there |
| `#private_scope` targets and anonymous namespace helpers | Current implementation | Supply native dependencies explicitly |
| `src/annotation/*.cpp` | Native host processor | Executed during generation with explicit permission |
| `src/cpp/` | Handwritten C++ | Compile with generated sources |

## Dependencies · 依赖和顺序

| 依赖类型或写法 | covac 的处理方式 | 源码中需要写什么 |
| --- | --- | --- |
| Cova 类、结构体 | 自动解析类型依赖，按值字段和基类需要完整定义 | 直接使用类型名 |
| Cova 枚举 | 自动引入枚举定义 | 按作用域引用，如 `State::ready` |
| Cova 类型别名 | 自动引入别名声明及其依赖 | 直接使用别名 |
| Cova 函数调用 | 自动引入所需声明 | 同名函数用命名空间限定 |
| 类或结构体的指针、引用 | 自动选择前置声明或完整定义 | 通常无需手写前置声明 |
| 同文件全局变量、常量 | 自动分析依赖并排序 | 直接引用，避免循环初始化 |
| 跨文件全局变量、常量 | 按显式导入建立依赖，即使在同一命名空间也适用 | 写 `using config::limit;`，或手动 `#include("config.hpp")` 后使用 `config::limit` |
| 标准库、第三方库 | 保留手写的头文件引用 | 显式 `#include` 对应的原生头文件 |
| 普通命名空间作用域的 `using` | 写入公开头文件 | 公开接口需要该名称时使用 |
| `#private_scope` 内的 `using` | 只写入当前实现文件 | 仅实现需要该名称时使用 |
| `using namespace config;` | 参与名称查找，不自动引入跨文件变量或常量 | 需要某个值时仍须单独导入或包含头文件 |
| 模板实现 | 保留在头文件中 | 确保模板所需的声明在头文件中可见 |

- [Owner](generated.md#owner) ↔ [Pet](generated.md#pet) uses pointers in both directions. covac supplies forward declarations. Dereferencing `pet` in the method body requires its definition in the implementation. Two objects cannot contain each other by value.
- [Rules](generated.md#rules) defines `limit` before `base`. Follow the includes from the header for `limit` to the declaration of `base`. A cyclic initializer still has no valid order. Friendship lets `Inspector` read the private value. It does not make the field public.
- [Types](generated.md#types) combines `struct alignas(8) Record`, nested `Data`, scoped `State`, and a class template with a multi-variable declaration. The native test checks alignment and reads the nested values. Both Types and Pet are header-only. The test checks that neither emits a CPP.

依赖按名称查找后的完全限定名建立。显式的 `::blue::pick` 从全局查找，`pick` 结合当前命名空间与 using 查找。两者若解析到同一符号，内部键均为 `blue::pick`。同名的 `red::pick` 单独维护。同一完全限定名下的函数按重载集合维护依赖，具体重载由 C++ 编译器选择。业务代码的内联辅助函数检查也使用这个规则。原生 Processor 的名称查找由宿主 C++ 编译器完成。

相互引用的指针可以依靠自动前置声明。按值字段、基类以及需要访问成员的表达式需要完整类型。
枚举项要按所属作用域使用，例如 `demo::Record::State::ready`。模板实例化时要能看到模板体和依赖。
同一类的定义与成员实现放在一起，生成器不会隐式合并跨文件的类片段。

## Names and annotations · 名称与注解

Compare [Math](generated.md#math) and [View](generated.md#view). The two functions named `adjust` live in separate namespaces.
Public `using scaled::adjust` makes `api::adjust(5)` return 10. The private import selects `plain::adjust` inside the implementation. Adding the anonymous helper's 3 gives `demo::read(5) == 9`.
Named Cova imports can bring in the defining header before the import. Native library names still require a native include.

普通命名空间中的 `using` 进入公开头。仅实现需要的导入和头文件放进 `#private_scope`。
私有块控制输出位置，内部链接仍需匿名命名空间或 `static`。不要在仅实现可见的块里定义公开模板需要的名称。
依赖分析按声明和名称收集信息，并不完整求解 C++ 重载与遮蔽。

### Explicit value imports · 跨文件变量与常量

Use a named namespace-scope `using` to request a cross-file value dependency. See [Rules](generated.md#rules) and [View](generated.md#view).
Public `using demo::limit;` exports `api::limit`. The private import of `demo::base` is emitted only in View.cpp.
For a namespace, use `using namespace config;` for name lookup only. A bare `using config;` cannot import a namespace. Same-unit values still participate in automatic dependency ordering. Type and function lookup is unchanged.

迁移已有代码时，在使用方的命名空间中写 `using config::limit;`。仅 CPP 使用时放进 `#private_scope`。
同一命名空间分布在不同文件中也需要显式导入。使用全局命名空间的值可写 `using ::limit;`。
`using namespace config;`、单独写 `config::limit` 或使用同名局部变量，都不会让生成器自动引入外部变量的定义。
也可以手写 `#include("config.hpp")` 并直接使用 `config::limit`，无需再写 `using`。仅 CPP 使用时将 include 放在 `#private_scope` 中。该规则控制生成的依赖。若原生头已间接提供声明，C++ 编译器仍可正常解析它。

### Cova 2

`.cova` files use annotations exclusively. Native preprocessor directives are rejected inside Cova. Processor implementation files are ordinary C++ and use native directives. Use one declarator per declaration. Use constants, inline functions or a processor instead of defining a textual macro. Ordinary C++ headers and generated files retain native syntax.

```cpp
#include("cstdint")
#private_scope {
    #include("algorithm")
    constexpr int step = 2;
}
#if(defined(FAST)) {
#Pack(1)
struct Data { char tag; std::uint32_t id; };
} #else {
struct Data { std::uint32_t id; };
}
```

普通作用域的 `#include("path")` 由内置 Processor 生成公开头引用，私有作用域的引用进入实现文件。路径使用正斜杠。条件注解还有 `#ifdef(NAME)`、`#ifndef(NAME)`、`#elif(expr)`。单个目标可以省略花括号，多个目标共用一个分支时用块。相邻分支组成同一组，生成器自动补齐 `#endif`。需要独立的 C++ 局部作用域时，在分支内再写一层花括号，条件由目标 C++ 预处理器求值。不要在 Cova 中写原生宏定义或预处理指令。自定义注解使用 `#Name` 或 `#ns::Name(key = value)`，由 Processor 读取。原生库的宏调用与普通函数调用在语法上可能完全相同，编译器不会读取外部头文件来区分它们。

### Single targets · 单目标绑定

`#if`, `#ifdef`, `#ifndef`, `#elif` and `#else` can each guard one annotation subject or a block. Start each arm with its condition. Declarations and definitions retain their guards after splitting.

```cpp
#private_scope
#include("algorithm")

#private_scope
constexpr int cap = 10;

#ifdef(FAST)
int limit(int x) { return (std::min)(x, cap); }
#elif(defined(DEBUG))
int limit(int x) { return x; }
#else
int limit(int x) { return x < cap ? x : cap; }
```

`#private_scope` applies at file or namespace scope. It sends one declaration, definition, import, standalone directive or explicit block to the implementation file. It does not change C++ linkage.

`#private_scope` 只用于文件或命名空间作用域。上例中仅 `<algorithm>` 和 `cap` 为实现文件私有，`limit` 的公开声明保留条件分支。单个 `#include` 或 `#undef` 自身就是目标，后面的声明不受影响。每个分支先写条件，再写该目标的其他注解。普通语句如 `return` 仍需放在显式注解块内。

### Scoped macros · 作用于单个目标或代码块的宏

Without braces, `#define` binds to the next annotation subject. Stacked annotations share that subject. A block groups multiple declarations or statements.

单个声明或定义可省略外层花括号。连续注解绑定到同一目标，多条声明或语句共用宏时保留显式块。

```cpp
#define(STEP, 2)
#Update(order = 10)
int advance(int value) { return value + STEP; }
```

```cpp
#define(API_VERSION, 2) {
    struct Api {
        int version() { return API_VERSION; }
    };
}
#private_scope {
    #ifndef(NOMINMAX) {
        #define(NOMINMAX) {
            #include("windows.h")
        }
    } #else {
        #include("windows.h")
    }
    #undef(near)
}
```

`#define(NAME) { ... }` 定义无值宏。`#define(NAME, value) { ... }` 接受单个标识符、数值、字符、普通字符串或布尔字面量。也可使用两个连续的类型或修饰标记，例如 `#define(FT_CALLBACK_VOID, void CALLBACK) { ... }`。对象宏不接受复合表达式。

```cpp
#define(BOX3D_FUNCTION(name), resolve(#name)) {
    auto lookup() { return BOX3D_FUNCTION(b3World_Step); }
}
#define(ADD(x, y), ((x) + (y))) {
    int sum() { return ADD(1, 2); }
}
```

函数宏的形参必须是互不重复的标识符，替换内容为单行表达式。可以直接写 `#name` 或将其作为函数实参。covac 核对形参后生成 `#define BOX3D_FUNCTION(name) resolve(#name)`，由 C++ 预处理器将示例调用展开为 `resolve("b3World_Step")`。不支持可变参数和 `##` 拼接。

Before the subject, covac emits `#pragma push_macro("NAME")`, `#undef NAME`, and the new definition. After the subject, it emits `#pragma pop_macro("NAME")`, restoring the previous definition or undefined state. These pragmas are supported by GCC, Clang and MSVC but are not ISO C++ directives. Standalone `#undef(NAME)` still removes the active definition without saving it.

Processor 在目标前生成 `#pragma push_macro("NAME")`、`#undef NAME` 和新的 `#define`，目标后生成 `#pragma pop_macro("NAME")`，恢复进入前的宏定义或未定义状态。该机制支持嵌套同名宏，使用 GCC、Clang 和 MSVC 支持的非 ISO C++ pragma。花括号界定生成范围，不产生 C++ 作用域。拆分方法时，头文件声明和实现文件定义各自保留成对的宏边界。私有块只写入实现文件。单独的 `#undef(NAME)` 仍用于主动清除当前宏定义，不保存宏状态。

### 主体包裹与拆分

`#define` 使用统一的注解目标绑定，可包裹显式块、类型声明、类型别名、模板、变量、字段、函数和方法。普通表达式或 `return` 语句需要显式块。相邻的多层注解按源码顺序进入，按相反顺序退出。

```cpp
#if(defined(_WIN32))
#define(VERSION, 2)
class Player {
public:
    int version() { return VERSION; }
    int next() { return VERSION + 1; }
};
```

处理器通过 ctx.wrap(tag, before, after) 提交一次包裹。头文件保留类声明，实现文件把同一个类投影成匿名分组，两个方法共用一组包裹，不额外生成花括号。没有实现时，整个分组从实现文件裁剪。连续条件分支作为整体裁剪，保留必要的空分支。自定义处理器通过 tag.subject() 获取同一目标。

## Processors · 注解

在 `src/annotation` 下新建原生 C++ 文件，例如 `Inspect.cpp`。使用 `#include <annotation.hpp>`，直接继承 `cova::Processor<Inspect>`。类定义会触发静态注册，无需额外宏或实例。可以在同一个文件中定义多个处理器。普通辅助类无需继承任何接口。需要共享抽象基类时，可写 `template<class T> struct Pass : cova::Processor<T> {};`，然后让具体类继承 `Pass<自己的类名>`。共享声明请放在 C++ 头文件中。旧的 `.cova` 处理器输入会报错。

静态初始化把回调放入注册表。执行程序先调用内置规则，再按相对路径和文件内注册顺序调用用户处理器。添加处理器无需编辑 `main()`。C++ 不保证模板静态对象按源码顺序初始化，有先后要求的处理器应拆到不同文件并通过文件名排序。保留的 `src/annotation/processors/` 子目录用于独立的自由函数入口，每个文件提供一个 `void process(cova::Context&)`。

无参注解可省略括号。`#Tag` 与 `#Tag()` 等价，`#else`、`#endif` 和 `#private_scope { ... }` 也接受空括号。需要参数时仍须写括号，例如 `#if(DEBUG)`。Processor 用 `tag.arguments()` 读取参数，两种无参写法都返回空列表。

业务代码的内置和用户 Processor 在同一轮顺序执行，读取同一份只读快照。所有输出等整轮成功才合并。例如 `#Pack(1) #Inspect(17) struct Data { char x; int y; };` 中的两个注解都指向同一个结构体。用户 Processor 可以检查原始参数和主体。

```cpp
#include <annotation.hpp>

struct Inspect : cova::Processor<Inspect> {
    void process(cova::Context& ctx) override {
        for (auto tag : ctx.annotations("Inspect")) {
            auto type = tag.subject();
            if (!type || type.type() != "struct_specifier")
                ctx.error(tag, "Inspect requires a struct");
            ctx.addInclude(tag, "vector");
        }
    }
};

```

- `ctx.annotations()` 按输入文件和源码顺序返回所有注解。传入名字可筛选。独立指令不保证有主体，先判断 `tag.subject()` 是否有效。
- `ctx.roots()` 和 `ctx.root(fileId)` 访问原始语法树。对 SDK 类、字段、方法或函数调用 `ctx.cst(item)` 可以回到语法节点。
- `field("name")`、`parent()`、`firstChild()`、`nextSibling()` 和 `children()` 用于导航。`children(true)` 只取具名子节点。`arguments()` 排除注释并保留原始表达式节点。需要求值结果时使用声明的 `annotation("Inspect").get<int>(0)`。
- `text()` 取原文，`span()` 给出文件编号和 UTF-8 字节区间 `[begin, end)`。节点只在快照有效期内可用。用 `ctx.wrap(tag, before, after)` 包裹主体，或用 `ctx.addInclude(tag, path)` 在注解处生成引用。同一位置的重复指令会报错。
- 生成的片段不会递归触发用户 Processor。完整混合示例见 [test_same_round_builtin_and_custom_cst](../tests/test.py)。

### Processor 注入方式

在 `process(Context& ctx)` 中，先确定要修改的是注解所在的主体、已有声明中的某个位置，还是需要新建的声明。以下接口见 [Context](../tools/covac/processor/Context.hpp)。

| 目的 | 接口 | 生成规则 |
| --- | --- | --- |
| 包裹主体 | `ctx.wrap(tag, before, after, joinsNext = false)` | 随主体投影到头文件和实现文件，保留嵌套关系 |
| 引入头文件 | `ctx.addInclude(tag, "vector")` | 在注解位置生成 `#include <vector>`，按所在作用域决定可见性。路径不带引号或尖括号 |
| 原位生成指令 | `ctx.directive(tag, "#undef near")` | 用给定文本替换注解。同一位置只能提交一次指令 |
| 插入原始 C++ | `ctx.insertCpp(position, code)` | 使用项目快照中的声明定位。片段不参与依赖分析，需自行提供标点、访问限定和依赖 |
| 新增类成员 | `ctx.addMember(cls.qualified, code)` | 解析为类内 Cova 代码，参与依赖分析和声明、实现拆分 |
| 新增同级声明 | `ctx.addDeclaration(cls.qualified, code)` | 以类、结构体或类型别名的限定名定位，放在同一源单元和命名空间 |
| 新增源单元 | `ctx.addUnit("game/Report", code)` | 路径相对生成根目录，不带扩展名。单元内容自己声明命名空间，按常规规则生成文件 |

#### insertCpp 的四个位置

| 位置 | 类或结构体 | 函数或方法 |
| --- | --- | --- |
| `before()` | 类定义前 | 声明前 |
| `after()` | 类定义后 | 声明后 |
| `bodyStart()` | 类体左花括号后 | 函数体开头 |
| `bodyEnd()` | 类体右花括号前 | 函数体末尾，不保证在提前返回前执行 |

`before()` 和 `after()` 不会自动复制到拆出的函数实现。函数体插入只随实际函数体输出一次，内联定义留在头文件，拆出的定义写入实现文件。只有声明而没有函数体时，不能使用函数体位置。

例如处理一个继承 Node 的 Player 类时，可以在同一个 Processor 中分别提交以下操作。

```cpp
ctx.insertCpp(cls.bodyStart(), "GDCLASS(Player, Node)");
ctx.addMember(cls.qualified, "public: int health() const { return 100; }");
ctx.addDeclaration(cls.qualified, "int defaultHealth() { return 100; }");
ctx.addUnit("game/Report", "namespace game { int count() { return 1; } }");
```

`GDCLASS` 只进入类定义。成员 `health` 按普通方法拆分，`defaultHealth` 是类外函数。可运行项目见 [Godot 类注册](../examples/godot_macro) 和 [Batch 独立单元](../examples/batch)。

#### wrap 如何处理拆分和空分支

```cpp
#if(FEATURE) {
    #if(USE_EXTERNAL)
    int read();
    #else
    int read() { return 42; }
}
```

头文件在两个分支中都有声明。实现文件只在第二个分支中有函数体，仍需保留第一个条件。略去文件引用和行号后，结果如下。

```cpp
#if FEATURE
#if USE_EXTERNAL
#else
int read() { return 42; }
#endif
#endif
```

`DirectiveProcessor` 识别相邻的条件分支，调用 `ctx.wrap(tag, before, after, true)` 将当前主体与下一个兄弟主体连接，在最后一个分支生成 `#endif`。Cova 源码不能手写 `#endif`。任何 Processor 都能使用这个连接参数。[生成器](../tools/covac/emit/Projection.hpp) 只根据连接标记和内容裁剪，整组为空时才去掉整组。

给类加 `wrap` 时，类定义和实现侧的匿名分组都继承包裹。匿名分组没有 C++ 花括号，也不会复制类体的 `insertCpp` 文本。嵌套块按层次展开，函数体内的局部块只随函数体输出。生成片段不会递归调用用户 Processor。

[Dictionary](../examples/dictionary/src/annotation/Updates.cpp) reads `#Update(order = ...)` and generates a method. The sample starts at 0, adds 3 and doubles to 6. [Batch](../examples/batch) orders work across classes. [Type references](../examples/type_ref), [aliases](../examples/alias_annotation) and [inheritance](../examples/inheritance) exercise the SDK on related declarations.

[Godot](../examples/godot_macro) shows two distinct insertion points. `ctx.insertCpp` inserts the GDCLASS macro immediately inside the class. `ctx.addMember` adds a method that goes through declaration and implementation generation.
The native entry registers the class at scene initialization. The script checks the result through ClassDB.

项目直接把 `src/annotation` 的原生 C++ 链接进 `covac`。只构建可信的 Processor，静态注册代码会在 `main` 之前运行。业务文件不参与编译器构建。

注解字典在转译时读取。普通字符串、布尔值、十进制整数和小数分别对应 `std::string`、`bool`、`int` 和 `double`。调用、模板实例化和算术表达式保留源码，例如 `#Tag(n = std::max(1, 4))` 的 `tag.get<cova::Expression>("n").spelling` 返回 `std::max(1, 4)`。旧版直接取 `get<int>("n")` 的代码需要调整。需要计算时，可改写成 `#Tag(a = 1, b = 4)`，由 Processor 调用 `std::max(tag.get<int>("a"), tag.get<int>("b"))`。
插入的原始 C++ 片段要自行提供分号和依赖。遇到复杂声明先尝试类型别名，或将独立的原生接口留在 `src/cpp`。
