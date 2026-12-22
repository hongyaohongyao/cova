<div align="center">

# Cova

**Code Organization and Versatile Architecture**

*一种 C++ 伴生语言，在保留原生性能的同时，增强代码组织能力、可扩展性和架构灵活性。*

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

![状态](https://img.shields.io/badge/status-experimental-orange) ![编译器](https://img.shields.io/badge/compiler-C%2B%2B20-blue) ![SDK](https://img.shields.io/badge/annotation%20SDK-C%2B%2B11-blue) ![构建](https://img.shields.io/badge/build-CMake%203.20%2B-informational) ![协议](https://img.shields.io/badge/license-MIT-green)

</div>

> [!IMPORTANT]
> **实验性原型 — v2.0.0-dev。** Cova 不是完整的 C++ 解析器，也不替代 Clang、GCC、MSVC。语言与 SDK 仍在迭代。主要验证环境为 Linux/GCC，Windows 和真实交叉编译平台尚需进一步测试。
## 为什么选择 Cova？

- **单文件开发，自动依赖管理。** 声明和实现写在同一个文件里，`covac` 自动生成头文件和前置声明。
- **更安全的宏。** 注解式宏具有明确的作用范围和自动清理机制，避免宏污染。
- **自定义代码生成。** 自定义 C++ 处理器可在构建时根据注解生成成员、函数或完整源文件。
- **原生 C++ 混编。** Cova 和 C++ 可互相引用公开头文件，一起编译链接，无需额外运行库。

## Cova 代码示例

`STEP` 仅在 `advance()` 的声明和实现范围内生效。`#Update(order = 10)` 为自定义处理器提供顺序信息，本身不会触发调度。

<!-- counter -->

**Counter.cova**

~~~cpp
#private_scope {
    #include("algorithm")
}

namespace demo {
    class Counter {
        int value = 0;
    public:
        #define(STEP, 2) {
            #Update(order = 10)
            int advance(int cap) {
                value = (std::min)(cap, value + STEP);
                return value;
            }
        }
    };
}
~~~

<!-- /counter -->

[查看 Counter 生成的 C++ 代码](docs/generated.md#counter) · [语法与依赖](docs/syntax.md) · [运行示例](examples/language/README.md) · [注解](examples/dictionary) · [Godot](examples/godot_macro)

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
src/annotation/*.cpp       src/cova/**/*.cova       src/cpp/**/*
         │                       │                        │
         │                       ▼                        │
         │                   收集声明                     │
         ▼                       │                        │
   covac 执行 Processor ◄───┘                        │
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

使用原生 `.cpp` 编写处理器。继承 `cova::Processor<自己的类名>` 即可自动注册，无需修改入口。参见 [Getter.cpp](src/annotation/Getter.cpp)。

公开头文件路径**不带 `cova/` 或 `cpp/` 目录前缀**：

```cpp
#include <game/Player.hpp>      // 来自 src/cova/game/Player.cova
#include <game/Player.fwd.hpp>  // 仅前置声明
#include <Physics.hpp>          // 来自 src/cpp/Physics.hpp
```

为处理源文件级别的假循环依赖，生成器可能将类型定义拆到内部 `detail/` 头文件；外部代码应引用公开头。

## 纯头文件与输出清单

默认情况下，只有类型声明、模板或头文件内定义的单元不生成单独的 `.cpp`。普通函数实现、实现文件中的全局定义、非空 `#private_scope` 和匿名命名空间仍会生成实现文件。将含实现的单元改为纯头文件后，重新生成会清除旧清单中由 covac 管理的过期实现文件。

构建系统可在 covac 成功返回后读取输出目录中的 `cova-outputs.txt`，每行是一个相对于该目录的输出路径。不要按输入文件名推断实现文件。随附的 CMake 集成在配置时固定源文件列表，显式使用 `--fixed-cpp-outputs` 保留每单元一个实现文件。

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

运行时动态生成和替换被注解的实现仍是设计目标，当前处理器仅在构建时运行。

Cova 专注声明组织，而非完整 C++ 语义分析。复杂模板定义、特化匹配由原生编译器处理，Cova 的轻量解析器尚不能接收全部合法 C++ 声明。复杂声明建议通过 `using` 别名或原生 `.hpp` 实现。**当前不支持隐式 Partial Class 合并。** 原生 C++ 插入代码同样必须满足 C++ 的声明与依赖规则。

已在 Windows x64 上用 MSVC 和 Godot 4.7.2 验证扩展编译、链接和脚本调用。Android 与 WebAssembly 尚未验证。

## 资源与贡献

[示例](examples) · [编译架构](docs/ARCHITECTURE.md) · [更新日志](CHANGELOG.md) · [贡献指南](CONTRIBUTING.md) · [Issues](https://github.com/hongyaohongyao/Cova/issues)

项目设计与文档形式参考了 [cppfront](https://github.com/hsutter/cppfront) 和 [godot-cpp](https://github.com/godotengine/godot-cpp) 等注重 C++ 生态互操作的项目；Cova 与它们相互独立。

**协议：** [MIT License](LICENSE)。欢迎参与开发与改进。
