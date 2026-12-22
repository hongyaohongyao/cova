<div align="center">

# Cova

**Code Organization and Versatile Architecture**

*A companion language for C++ that enhances code organization, extensibility, and architectural flexibility without sacrificing native performance.*

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

![Status](https://img.shields.io/badge/status-experimental-orange) ![Compiler](https://img.shields.io/badge/compiler-C%2B%2B20-blue) ![SDK](https://img.shields.io/badge/annotation%20SDK-C%2B%2B11-blue) ![Build](https://img.shields.io/badge/build-CMake%203.20%2B-informational) ![License](https://img.shields.io/badge/license-MIT-green)

</div>

> [!IMPORTANT]
> **Experimental prototype — v2.0.0-dev.** Cova is not a complete C++ parser or a replacement for Clang, GCC, or MSVC. Features and APIs are evolving. Linux/GCC has received the most testing; Windows and real cross-platform builds need further validation.
## Why Cova?

- **Single-file development, automatic dependency management.** Write declarations and definitions together and let `covac` generate headers and forward declarations.
- **Safer macros.** Annotation-based macros with explicit scope and automatic cleanup prevent unintended macro leakage.
- **Custom code generation.** User-defined C++ processors generate members, functions, or entire source files from annotations at build time.
- **Native C++ interoperability.** Cova and C++ can include each other’s public headers and build together without a separate runtime.

## Cova by Example

`STEP` is scoped to `advance()`. `#Update(order = 10)` supplies metadata for a custom processor and does not schedule calls on its own.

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

[View the generated C++ for Counter](docs/generated.md#counter) · [Syntax](docs/syntax.md) · [Run examples](examples/language/README.md) · [Annotations](examples/dictionary) · [Godot](examples/godot_macro)

## Quick start

**Requirements:** CMake 3.20+, a C++20-capable compiler for building `covac`, a C++ compiler for your target, and optionally Ninja. Python 3.9+ enables additional integration tests.

```sh
# From the root of the Cova repository
cmake -S . -B build -G Ninja -DCOVA_GAME=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

A smaller example without custom processors:

```sh
cmake -S examples/minimal -B build-minimal -G Ninja
cmake --build build-minimal --parallel
```

Or run the **subproject integration example**:

```sh
cmake -S examples/subproject -B build-subproject -G Ninja
cmake --build build-subproject --parallel
./build-subproject/subproject_app
# subproject Cova: 7
```

Use a different generator if Ninja is unavailable. On multi-configuration generators, specify `--config Release` when building or running tests; executable paths differ by platform.

## Add Cova to your own project

Recommended layout:

```text
MyGame/
├── CMakeLists.txt
├── third_party/
│   └── cova/                 # separate Git submodule
└── src/
    ├── annotation/          # host-only processors
    ├── cova/                # Cova business code (.cova)
    └── cpp/                 # handwritten C++ (.hpp/.cpp)
```

```sh
git submodule add https://github.com/hongyaohongyao/Cova.git third_party/cova
git submodule update --init --recursive
```

Your `CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.20)
project(MyGame LANGUAGES CXX)

add_subdirectory(third_party/cova EXCLUDE_FROM_ALL)
add_executable(game)
set_target_properties(game PROPERTIES
    CXX_STANDARD 11 CXX_STANDARD_REQUIRED YES CXX_EXTENSIONS OFF)
cova_target_sources(game ALLOW_ANNOTATIONS HOST_STD 11)
```

The application can stay on C++11 while `covac` is built with C++20. Processors are linked into the project compiler on the **host** (not linked into the game); cross-compilation uses a separate native build for the tool. Set `COVA_HOST_CXX` when the host compiler cannot be discovered automatically. See [the working subproject example](examples/subproject/README.md).

## How it works

```text
src/annotation/*.cpp       src/cova/**/*.cova       src/cpp/**/*
         │                       │                        │
         │                       ▼                        │
         │                 collect declarations           │
         ▼                       │                        │
covac runs processors ◄────────┘                        │
         │                                                │
         └─ metadata + generated declarations             │
                           │                              │
                           ▼                              │
               generate .hpp / .fwd.hpp / .cpp            │
                           │                              │
                           └───────────────┬──────────────┘
                                           ▼
                                  native C++ compiler
                                           │
                                           ▼
                                       application
```

Define `struct Getter : cova::Processor<Getter>` in a native `.cpp` file. Inheritance registers the processor automatically. See [Getter.cpp](src/annotation/Getter.cpp).

Public include paths do **not** contain a `cova/` or `cpp/` prefix:

```cpp
#include <game/Player.hpp>      // generated from src/cova/game/Player.cova
#include <game/Player.fwd.hpp>  // forward declarations only
#include <Physics.hpp>          // handwritten src/cpp/Physics.hpp
```

The generator may split type definitions into internal `detail/` headers to avoid artificial file-level include cycles. Native clients should use the public headers.

### Namespace imports

A namespace-scope `using` declaration is part of the generated header, including when it imports a function. Put implementation-only imports inside `#private_scope { ... }`. They appear only in the generated implementation file. For named imports, covac looks up the Cova declaration and includes its dependencies before the import. Native library declarations still require their native headers.

## API overview

| API | Purpose |
| --- | --- |
| `ctx.classes("Tag")`, `ctx.fields("Tag")` | Discover tagged declarations |
| `ctx.methods("Tag")`, `ctx.functions("Tag")` | Discover tagged callables |
| `decl.has("Tag")`, `decl.annotation("Tag")` | Read a declaration's annotation dictionary |
| `tag.get<int>("order", 0)` | Read named or positional arguments |
| `cls.spelling()` | Access original source via a source span (no stored duplicate text) |
| `ctx.addMember(...)`, `ctx.addUnit(...)` | Generate members or independent source units |
| `ctx.insertCpp(position, code)` | Insert a raw C++ fragment at a declaration location |

Annotations and processors **only run at build time**. The application links generated C++ and handwritten C++; it does not link `covac`, or the annotation SDK. See [the architecture notes](docs/ARCHITECTURE.md).

## Current boundaries

Generating and replacing annotated implementations at runtime is a design goal. Processors currently run only at build time.

Cova intentionally prioritizes declaration organization over a complete C++ semantic model. Complex template definitions and specialization matching are left to the native C++ compiler; the Cova declaration parser may not accept all valid C++ constructs. For complex type declarators, use `using` aliases (or handwritten C++ headers) when practical. There is **no implicit partial-class merging**. Generating or inserting raw code does not bypass native C++ type or header requirements.

Verified on Windows x64 with MSVC and Godot 4.7.2. Android and WebAssembly remain unverified.

## Project resources

- [Examples](examples) · [Architecture](docs/ARCHITECTURE.md) · [Changelog](CHANGELOG.md)
- [Contribution guide](CONTRIBUTING.md) · [Issue tracker](https://github.com/hongyaohongyao/Cova/issues)
- [cppfront](https://github.com/hsutter/cppfront), [godot-cpp](https://github.com/godotengine/godot-cpp) — useful references for interoperability-focused compiler projects and project documentation; Cova is independent of both.

## License

Cova is distributed under the [MIT License](LICENSE). Contributions are welcome—see [CONTRIBUTING.md](CONTRIBUTING.md).
