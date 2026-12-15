# Cova 如何拆分 .hpp 和 .cpp

从两个问题理解拆分。类的花括号在实现文件里消失后，谁来保留类上的条件？两个类型互相引用时，哪些定义真的必须先出现？

## 1. 类在实现树里留下一个匿名块

把下面的代码保存为 `guarded/Guarded.cova`。这里把注解直接标在类上，没有额外的条件块。

```cpp
#if(ENABLE_COUNTER)
struct Guarded {
    int one() { return 1; }
    int two() { return 2; }
};
```

运行 `covac transpile guarded -o out2`。下面省略生成器注释、空行和用于定位源文件的 `#line`。

**out2/include/Guarded.hpp**

```cpp
#pragma once
#include <Guarded.fwd.hpp>

#if ENABLE_COUNTER
struct Guarded {
    int one();
    int two();
};
#endif
```

**out2/src/Guarded.cpp**

```cpp
#include <Guarded.hpp>

#if ENABLE_COUNTER
int Guarded::one() { return 1; }
int Guarded::two() { return 2; }
#endif
```

注意两个方法共用一对条件指令。若直接把所有方法平铺到文件根节点，类上的条件就会丢失。若把条件复制到每个方法上，两个方法又会分别展开一遍。covac 保留了它们的共同父节点。

```text
源主体                               声明侧                         实现侧
Guarded [wrap]                       Guarded [wrap]                 AnonymousBlock [同一 origin]
├─ one  (header, impl)               ├─ int one();                  ├─ int Guarded::one() { … }
└─ two  (header, impl)               └─ int two();                  └─ int Guarded::two() { … }
```

图中展示的是逻辑层级。声明侧由 `type_text()` 递归写类体，实际实现没有为每个字段再复制一棵独立的类树。实现侧的匿名块是编译器内存中的分组，不输出花括号、匿名命名空间或任何运行时代码。方法的类归属由 `Guarded::` 表达。

### 从源码跟踪一个方法

1. [Subject.hpp](../tools/covac/model/Subject.hpp) 中 `Decl` 是 `Subject` 的别名。`members` 表示成员归属，`parent_block` 记录外围块，`wrap` 保存前后文本和兄弟连接标记。`header`、`impl` 分别保存两个输出方向的文本。
2. [Splitter.cpp](../tools/covac/split/Splitter.cpp) 的 `split()` 先递归拆成员。方法的实现签名在这里组装。即使类自己没有 `impl`，其成员仍可能有实现。
3. [Projection.cpp](../tools/covac/emit/Projection.cpp) 的 `project_definition()` 先调用 `append(s, true)`，再递归处理成员，最后才判断当前主体的 `impl` 是否为空。若把空实现判断提前到递归之前，普通类的所有方法都会丢失。
4. `ProjectedSubject::append()` 在实现侧把记录类型映射成 `Kind::AnonymousBlock`，保留指向原主体的 `origin`。外围显式块由 `scope()` 沿 `parent_block` 恢复为 `Kind::Block`。两者来源不同，可以嵌套。
5. `contents()` 递归收集子节点文本，再从 `origin->wrap` 读取包裹。裁剪和包裹依赖层级与内容，单独一个 `AnonymousBlock` 枚举值并不会生成指令。若所有成员都留在头文件，实现侧的空分组随之消失。

### 为什么 GDCLASS 不会跟到实现文件

| 操作 | 写入位置 | 拆分后的效果 |
| --- | --- | --- |
| `ctx.wrap(tag, before, after)` | 主体外层 | 声明与实现共用包裹，空组可裁剪 |
| `ctx.insertCpp(cls.bodyStart(), code)` | 类体开头 | 只有 `type_text()` 写类体时输出，例如 `GDCLASS` |
| `ctx.insertCpp(method.bodyStart(), code)` | 方法体开头 | `function_text()` 只在真正有函数体的一侧插入 |
| `ctx.addMember(cls.qualified, code)` | 新成员 | 与已有成员一起参与拆分与依赖分析 |

插入位置由 [Apply.cpp](../tools/covac/processor/Apply.cpp) 的 `insert_cpp()` 记录。投影时不重新执行 Processor。更多接口见 [注入方式](syntax.md#processor-注入方式)。

### 为什么有时必须保留空块

若 `#if` 内只有声明，`#else` 内才有函数体，实现侧必须保留空的首分支，否则条件就变了。[DirectiveProcessor](../tools/covac/processor/builtin/DirectiveProcessor.hpp) 识别相邻分支，给非末分支设置 `joinsNext = true`，只在末尾补 `#endif`。生成器只看 `joins_next`，连续兄弟中任一有内容就保留整组。其他 Processor 也可以使用这一机制。Cova 源码手写 `#endif` 会被拒绝。

## 2. 为什么文件互相引用仍能编译

[Planner](../tools/covac/dependency/Planner.cpp) 按限定名维护类型依赖。需要完整定义的边才约束类型定义顺序。文件名互相出现不代表对象布局存在循环。

**cycle/A.cova**

```cpp
struct A { B* b = nullptr; int read() const { return b->value; } };
```

**cycle/B.cova**

```cpp
struct B { A owner; int value = 7; };
```

执行 `covac transpile cycle -o out3`。生成结果中有三处关键差别。

| 输出文件 | 实际生成的依赖 | 原因 |
| --- | --- | --- |
| `include/detail/A.hpp` | `struct B;` | 指针字段只需要知道 B 是类型 |
| `include/detail/B.hpp` | `#include <detail/A.hpp>` | 按值字段需要 A 的大小和布局 |
| `src/A.cpp` | `#include <A.hpp>` 和 `#include <detail/B.hpp>` | 拆出的 `A::read()` 要访问 B 的成员 |

```text
头文件完整定义依赖     B ──按值──▶ A
头文件声明依赖         A ──指针──▶ B
实现文件完整定义依赖   A.cpp ──访问成员──▶ B
```

这里没有自动改变字段类型。把访问成员的函数体移到实现文件后，头文件不再需要为这段访问引入 B 的完整定义。若强制内联，函数体仍在头文件中，必须重新判断依赖。

### 如何决定保留哪些 include

1. `Planner::scan()` 区分声明、签名、函数体和实现中的引用。`Needs::add()` 合并同一目标的要求。按值字段、基类等必须完整的使用优先于仅需声明的使用。
2. 对部分方法签名、智能指针等，分析器会记录可选的完整定义依赖。具体资格受默认参数、内联、作用域限定等影响。不能把所有模板参数或所有指针都视为可安全前置声明。
3. `analyze()` 尝试恢复可选的完整引用。对候选边 A → B，从 B 沿已有完整依赖搜索 A。若能到达，恢复它会闭环，保留声明即可。若不能到达，就恢复完整引用。这一步只处理可选边。
4. 深度优先遍历完整依赖图，用当前递归路径识别真正的环。`dependencies()` 为各源单元规划依赖和顺序，`render()` 写出头文件与实现文件。拆成按类型组织的 `detail` 头，可以避免为了一个类型引入整个公共头。

### 哪些环不能自动打破

把两份输入分别改为 `struct A { B b; };` 和 `struct B { A a; };`，会得到以下诊断。

```text
complete type dependency cycle: A -> B -> A
```

两个对象都按值包含对方，没有有限的对象布局。增加前置声明、调整 include 顺序或使用 `#pragma once` 都无法解决。应由作者决定是否引入指针、句柄或提取独立的共享数据。若依赖仅来自函数体，可先检查能否把函数体移出头文件，保留原有对象布局。

[Resolver.cpp](../tools/covac/dependency/Resolver.cpp) 另行检查类型别名循环和继承循环。遇到 `cyclic type alias` 或 `inheritance cycle` 时，应检查别名链和基类链。跨文件变量与常量另有[显式导入规则](syntax.md)。


## 3. 从 CST 到输出文件

| 阶段 | 对应源码 | 关键操作 |
| --- | --- | --- |
| 收集主体 | [SourceContext.hpp](../tools/covac/syntax/SourceContext.hpp)、[SubjectBuilder.hpp](../tools/covac/syntax/SubjectBuilder.hpp) | `source_steps` 依次收集 Tree-sitter CST 节点、绑定注解、映射主体、建立声明索引。`SubjectBuilder` 从节点字段和源码区间提取参数、函数体等片段 |
| 处理注解 | [Compiler.cpp](../tools/covac/Compiler.cpp)、[Bindings.cpp](../tools/covac/syntax/Bindings.cpp)、[Apply.cpp](../tools/covac/processor/Apply.cpp) | `compile_project()` 在 Processor 运行前解析快照类型，合并补丁后再次解析类型。新增成员因此能参与后续拆分。保留的函数体等源码片段由 `bind_wraps()` 在 CST 边界应用包裹 |
| 拆分 | [Splitter.cpp](../tools/covac/split/Splitter.cpp) | `split_definitions()` 消费映射时记录的 `Definition`，根据最终成员列表处理类内返回类型，组装限定名、参数、构造初始化列表和函数体 |
| 规划与写出 | [Planner](../tools/covac/dependency/Planner.cpp)、[Emitter](../tools/covac/emit/Emitter.cpp)、[FileWriter](../tools/covac/emit/FileWriter.cpp) | `emit_project()` 组织依赖分析和投影。普通单元可按类型生成独立头文件。需要保持条件顺序的单元可直接在公共头写定义，并让对应的 detail 头引用公共头 |

### 常见定义的去向

| 输入 | 头文件 | 实现文件 |
| --- | --- | --- |
| 普通带体方法 | 声明保留默认参数 | 限定名定义，去掉参数默认值 |
| 构造函数 | 声明 | 初始化列表随拆出的函数体 |
| 普通模板定义 | 保留模板定义，供实例化使用 | 不为模板本身另写普通函数定义 |
| 显式 inline、constexpr、consteval 函数，或无尾置返回类型的推导 auto 函数 | 通常保留函数体 | 文件局部 static 函数按局部规则处理 |
| 普通非 inline、非 static 的全局变量定义 | extern 声明 | 定义和初始化 |
| 命名空间作用域 constexpr 变量 | 保留定义，必要时按 `__cpp_inline_variables` 补 inline | 不重复定义 |
| 文件局部 static 变量或函数、`#private_scope` 中的实现内容 | 不公开 | 留在实现侧 |

默认按需输出。纯头文件单元在没有实现内容时通常不生成 .cpp。固定输出模式 `fixed_cpp_outputs` 是例外。实际路径和清单以该次生成结果为准。

## 4. 完整案例：一个方法如何生成四个文件

在空目录中创建以下两个文件。命令假设 covac 已在 PATH 中，并使用 MSVC 开发者命令行。

**input/Counter.cova**

```cpp
namespace demo {
struct Counter {
    int value = 0;
    int add(int step = 1) { return value += step; }
    inline int current() const { return value; }
};
}
```

**main.cpp**

```cpp
#include <Counter.hpp>
int main() {
    demo::Counter c;
    if (c.add() != 1 || c.add(4) != 5) return 1;
    return c.current() == 5 ? 0 : 2;
}
```

```bat
covac transpile input -o out
cl /nologo /std:c++20 /EHsc /Iout\include main.cpp out\src\Counter.cpp /Fe:demo.exe
demo.exe
```

成功时进程返回 0。下面列出全部四个 C++ 文件，省略生成器注释，行号路径缩写为相对路径。

**out/include/Counter.fwd.hpp**

~~~cpp
#pragma once

namespace demo {
struct Counter;
}
~~~

**out/include/detail/demo/Counter.hpp**

~~~cpp
#pragma once

#include <Counter.fwd.hpp>

namespace demo {
struct Counter {
    int value = 0;
    int add(int step = 1);
    inline int current() const { return value; }
};
}
~~~

**out/include/Counter.hpp**

~~~cpp
#pragma once

#include <Counter.fwd.hpp>
#include <detail/demo/Counter.hpp>
~~~

**out/src/Counter.cpp**

~~~cpp
#include <Counter.hpp>

#line 4 "input/Counter.cova"
auto demo::Counter::add(int step) -> int { return value += step; }
~~~

`add` 的默认值只在调用者可见的声明中出现。实现中的 `auto ... -> int` 是生成器为命名空间中的此方法选择的尾置返回形式，返回类型仍为 int。`current` 显式标了 inline，因此实现侧的匿名块只剩 `add`。如果再把 `add` 标为 inline，且无其他实现内容，默认模式下整个实现分组和对应的 .cpp 都可以省去。
