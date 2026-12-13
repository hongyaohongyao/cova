<div align="center">

# Cova

**演进 C++，而非替代 C++。**

*一个轻量级的 C++ 源码转译前端，让代码组织和编译期代码生成更简单。*

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

![状态](https://img.shields.io/badge/status-experimental-orange) ![编译器](https://img.shields.io/badge/compiler-C%2B%2B20-blue) ![SDK](https://img.shields.io/badge/annotation%20SDK-C%2B%2B11-blue) ![构建](https://img.shields.io/badge/build-CMake%203.20%2B-informational) ![协议](https://img.shields.io/badge/license-MIT-green)

</div>

> [!IMPORTANT]
> **实验性原型 — v0.8.5。** Cova 不是完整的 C++ 解析器，也不替代 Clang、GCC、MSVC。语言与 SDK 仍在迭代。主要验证环境为 Linux/GCC，Windows 和真实交叉编译平台尚需进一步测试。

## 为什么做 Cova？

Cova 保留 C++ 语法、对象模型、库生态和原生编译器，专门自动化原本需要开发者手动维护的工作：跨 `.cova` 文件收集声明、生成头文件和前置声明、在**构建期间**运行自定义 Processor。生成的 C++ 和手写 C++ 统一编译链接，正式程序无需引入 Cova 运行库。

- **保留熟悉的 C++。** 类、结构体、函数、访问修饰符、继承和原生 C++ 库调用保持原有风格；主要新增语法是 `@` 注解。
- **自动生成头文件。** 输出 `.hpp`、`.fwd.hpp` 和 `.cpp`，自动处理常见的合法循环依赖。
- **字典式注解。** `@Update(order = 10)` 直接记录元数据，不必先定义注解类型。
- **可扩展 Processor。** 在 `src/annotation/` 实现 `cova::Processor`，查询声明、生成成员/文件或插入原生 C++ 代码片段。
- **原生双向混编。** 手写 C++ 通过 `<game/Player.hpp>` 引用 Cova 生成的公开接口。
- **支持 Git Submodule。** 用 `add_subdirectory()` 嵌入独立 Cova 仓库；构建时先编译宿主机上的 `covac`，再转译 `.cova` 并编译 App。

## 代码一览

`src/cova/game/Player.cova`：

```cpp
namespace game {

@AutoUpdate
class Player {
    int health = 100;

public:
    @Update(order = 10)
    void tick() { --health; }

    int getHealth() const { return health; }
};

}
```

`src/annotation/Updates.cova`：

```cpp
#include <annotation.hpp>

struct Updates : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& method : ctx.methods("Update")) {
            const auto& tag = method.annotation("Update");
            int order = tag.get<int>("order", 0);
            // 可通过 ctx.addMember()、ctx.addUnit()、ctx.insertCpp()
            // 根据元信息生成新的 Cova/C++ 代码。
            (void)order;
        }
    }
};
```

以上是 API 展示。可直接运行的完整示例见 [字典注解](examples/dictionary)、[跨类批量生成](examples/batch) 和 [Godot 宏](examples/godot_macro)。

## 快速开始

**环境要求：** CMake 3.20+、用于编译 `covac` 的 C++20 编译器、目标平台 C++ 编译器；建议安装 Ninja。Python 3.9+ 用于运行额外集成测试。

```sh
# 在 Cova 仓库根目录执行
cmake -S . -B build -G Ninja -DCOVA_GAME=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

最小示例（不依赖自定义注解）：

```sh
cmake -S examples/minimal -B build-minimal -G Ninja
cmake --build build-minimal --parallel
```

嵌入式 Subproject 示例：

```sh
cmake -S examples/subproject -B build-subproject -G Ninja
cmake --build build-subproject --parallel
./build-subproject/subproject_app
# 输出：subproject Cova: 7
```

没有 Ninja 时可选择其他 CMake 生成器。多配置生成器运行构建/测试时需要 `--config Release`，可执行文件路径也可能不同。

## 在自己的项目中使用

推荐目录：

```text
MyGame/
├── CMakeLists.txt
├── third_party/
│   └── cova/                 # 独立 Git Submodule
└── src/
    ├── annotation/          # 宿主机编译期 Processor
    ├── cova/                # Cova 业务源码
    └── cpp/                 # 原生 C++ 源码
```

```sh
git submodule add https://github.com/hongyaohongyao/Cova.git third_party/cova
git submodule update --init --recursive
```

业务项目的 `CMakeLists.txt`：

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyGame LANGUAGES CXX)

add_subdirectory(third_party/cova EXCLUDE_FROM_ALL)
add_executable(game)
set_target_properties(game PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
cova_target_sources(game ALLOW_ANNOTATIONS HOST_STD 11)
```

`covac` 使用 C++20 构建，但业务目标仍可使用 C++11。Processor 仅在宿主机执行，**不会链接进 App**。交叉编译时使用独立宿主机构建树生成 `covac`，必要时通过 `COVA_HOST_CXX` 指定宿主编译器。完整示例见 [examples/subproject](examples/subproject/README.md)。

## 编译流程

```text
src/annotation/*.cova      src/cova/**/*.cova       src/cpp/**/*
         │                       │                        │
         │                       ▼                        │
         │                   收集声明                     │
         ▼                       │                        │
   宿主机编译/执行 Processor ◄───┘                        │
         │                                                │
         └─ 新增成员/源码                                 │
                           │                              │
                           ▼                              │
                 生成 .hpp/.fwd.hpp/.cpp                  │
                           │                              │
                           └───────────────┬──────────────┘
                                           ▼
                                      原生 C++ 编译
                                           ▼
                                         App
```

公开头文件路径**不带 `cova/` 或 `cpp/` 目录前缀**：

```cpp
#include <game/Player.hpp>      // 来自 src/cova/game/Player.cova
#include <game/Player.fwd.hpp>  // 仅前置声明
#include <Physics.hpp>          // 来自 src/cpp/Physics.hpp
```

为处理源文件级别的假循环依赖，生成器可能将类型定义拆到内部 `detail/` 头文件；外部代码应引用公开头。

## 纯头文件与输出清单

默认情况下，只有类型声明、模板或头文件内定义的单元不生成单独的 `.cpp`。普通函数实现、实现文件中的全局定义、非空 `@private_scope` 和匿名命名空间仍会生成实现文件。将含实现的单元改为纯头文件后，重新生成会清除旧清单中由 covac 管理的过期实现文件。

构建系统可在 covac 成功返回后读取输出目录中的 `cova-outputs.txt`，每行是一个相对于该目录的输出路径。不要按输入文件名推断实现文件。随附的 CMake 集成在配置时固定源文件列表，显式使用 `--fixed-cpp-outputs` 保留每单元一个实现文件。

## 宏、模板与私有依赖

```cpp
#include <cstdint>
#define COVA_WIDTH 32

@private_scope {
    #if defined(_WIN32)
    #include <windows.h>
    #endif
    #include <algorithm>
}
namespace game {
    class Buffer {
        struct State;
    public:
        template<class T> T twice(T n) const { return n + n; }
        int width(int n) const { return (std::min)(COVA_WIDTH, n); }
    };
    struct Buffer::State { std::uint32_t size; };
}
```

公开代码直接书写。普通 include 默认公开，文件开头的 #define 可进入公共头文件前置区域。若同一文件中有对应的 #undef，则保留指令顺序，以便在生成实现时重现条件分支。文件或命名空间作用域下可使用 `@private_scope { ... }`，无需启用 Processor。私有块内的条件编译必须独立闭合。模板保留在头文件中，所依赖的声明也应公开。普通函数定义使用限定名，例如 `auto game::Buffer::width(int n) const -> int`。

### 实现文件中的辅助代码

在文件或命名空间作用域直接写匿名命名空间，covac 将它放进当前单元的 CPP 文件。只供实现使用的别名、using 指令或其他原生 C++ 声明也可以放进 @private_scope 块。

~~~cpp
@private_scope {
    #include <cmath>
}

namespace game {
    namespace {
        double distance2d(double x, double y) { return std::hypot(x, y); }
    }
    @private_scope {
        using Scalar = double;
        static Scalar radius() { return distance2d(3, 4); }
    }
    double diameter() { return 2 * radius(); }
}
~~~

这些块按出现顺序写入当前实现文件，在公开头文件之后、生成的函数定义之前。块内代码采用 C++ 原生语义，不参与 Cova 的符号索引或自动依赖分析。请显式包含其依赖。@private_scope 只控制输出位置，内部链接仍需使用匿名命名空间或 static。不要让公开头文件中的内联函数或模板依赖仅在实现文件中可见的名称。

## Processor 与字典注解

| API | 说明 |
| --- | --- |
| `ctx.classes("Tag")`、`ctx.fields("Tag")` | 查询带注解的类型和字段 |
| `ctx.methods("Tag")`、`ctx.functions("Tag")` | 查询带注解的方法和函数 |
| `decl.has("Tag")`、`decl.annotation("Tag")` | 判断并读取注解字典 |
| `tag.get<int>("order", 0)` | 读取命名参数或位置参数 |
| `cls.spelling()` | 通过源码范围读取完整原文，避免重复保存文本 |
| `ctx.addMember(...)`、`ctx.addUnit(...)` | 新增成员或独立源文件 |
| `ctx.insertCpp(position, code)` | 在指定声明位置插入原生 C++ 片段 |

注解、Processor 和 SDK **只服务于编译期**，正式 App 只包含生成的业务 C++ 及手写代码。更多细节见 [架构说明](docs/ARCHITECTURE.md)。

## 当前边界

Cova 专注声明组织，而非完整 C++ 语义分析。复杂模板定义、特化匹配由原生编译器处理，Cova 的轻量解析器尚不能接收全部合法 C++ 声明。复杂声明建议通过 `using` 别名或原生 `.hpp` 实现。**当前不支持隐式 Partial Class 合并。** 原生 C++ 插入代码同样必须满足 C++ 的声明与依赖规则。

已有测试覆盖头文件生成、类型引用、注解与 Processor、循环依赖、C++11 SDK 及 CMake 集成；Android、WebAssembly、Windows 和真实 Godot C++ 链接尚未完整验证。欢迎提交最小复现问题。

## 资源与贡献

[示例](examples) · [编译架构](docs/ARCHITECTURE.md) · [更新日志](CHANGELOG.md) · [贡献指南](CONTRIBUTING.md) · [Issues](https://github.com/hongyaohongyao/Cova/issues)

项目设计与文档形式参考了 [cppfront](https://github.com/hsutter/cppfront) 和 [godot-cpp](https://github.com/godotengine/godot-cpp) 等注重 C++ 生态互操作的项目；Cova 与它们相互独立。

**协议：** [MIT License](LICENSE)。欢迎参与开发与改进。
