<div align="center">

# Cova

**C++ evolved, not replaced.**

*A lightweight C++-to-C++ front end for simpler code organization and compile-time code generation.*

[English](README.md) · [简体中文](README.zh-CN.md) · [日本語](README.ja.md)

![Status](https://img.shields.io/badge/status-experimental-orange) ![Compiler](https://img.shields.io/badge/compiler-C%2B%2B20-blue) ![SDK](https://img.shields.io/badge/annotation%20SDK-C%2B%2B11-blue) ![Build](https://img.shields.io/badge/build-CMake%203.20%2B-informational) ![License](https://img.shields.io/badge/license-MIT-green)

</div>

> [!IMPORTANT]
> **Experimental prototype — v0.8.5.** Cova is not a complete C++ parser or a replacement for Clang, GCC, or MSVC. Features and APIs are evolving. Linux/GCC has received the most testing; Windows and real cross-platform builds need further validation.

## Why Cova?

Cova keeps the C++ language, object model, libraries, and native compiler. It focuses on work that a build tool can automate: collecting declarations across `.cova` files, generating public headers and forward declarations, and running user-defined processors **during the build**. Generated C++ is compiled alongside handwritten C++—no mandatory Cova runtime is linked into the application.

- **C++ syntax where it matters.** Ordinary classes, structs, functions, access specifiers, inheritance, and C++ library calls retain familiar syntax. Only `@` annotations are a language extension.
- **Generated headers, not handwritten boilerplate.** Cova creates `.hpp`, `.fwd.hpp`, and `.cpp` files and handles common legal circular dependencies.
- **Dictionary annotations.** `@Update(order = 10)` records metadata without declaring a custom annotation type.
- **User-defined processors.** In `src/annotation/`, implement `cova::Processor` to inspect declarations and emit members, new source units, or carefully placed C++ fragments.
- **Native interoperability.** Handwritten C++ includes generated headers such as `<game/Player.hpp>`. Both languages compile and link together.
- **Git-submodule friendly.** Embed the Cova repository using `add_subdirectory()`. Your build first builds the host-side `covac`, then transpiles `.cova`, then compiles the application.

## At a glance

`src/cova/game/Player.cova`:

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

`src/annotation/Updates.cova` (a build-time **C++** processor using the C++11 SDK):

```cpp
#include <annotation.hpp>

struct Updates : cova::Processor {
    void process(cova::Context& ctx) override {
        for (const auto& method : ctx.methods("Update")) {
            const auto& tag = method.annotation("Update");
            int order = tag.get<int>("order", 0);
            // Inspect metadata and generate Cova/C++ with ctx.addMember(),
            // ctx.addUnit(), or ctx.insertCpp().
            (void)order;
        }
    }
};
```

The real, compiling examples are in [examples/dictionary](examples/dictionary) (dictionary annotations), [examples/batch](examples/batch) (cross-type generation), and [examples/godot_macro](examples/godot_macro) (`GDCLASS` insertion). The snippets above illustrate the APIs; copy an example directory for a complete executable project.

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

The application can stay on C++11 while `covac` is built with C++20. The annotation runner is built for the **host** (not linked into the game); cross-compilation uses a separate native build for the tool. Set `COVA_HOST_CXX` when the host compiler cannot be discovered automatically. See [the working subproject example](examples/subproject/README.md).

## How it works

```text
src/annotation/*.cova      src/cova/**/*.cova       src/cpp/**/*
         │                       │                        │
         │                       ▼                        │
         │                 collect declarations           │
         ▼                       │                        │
compile/run processors ◄────────┘                        │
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

Public include paths do **not** contain a `cova/` or `cpp/` prefix:

```cpp
#include <game/Player.hpp>      // generated from src/cova/game/Player.cova
#include <game/Player.fwd.hpp>  // forward declarations only
#include <Physics.hpp>          // handwritten src/cpp/Physics.hpp
```

The generator may split type definitions into internal `detail/` headers to avoid artificial file-level include cycles. Native clients should use the public headers.

### Namespace imports

A namespace-scope `using` declaration is part of the generated header, including when it imports a function. Put implementation-only imports inside `@private_scope { ... }`. They appear only in the generated implementation file. For named imports, covac looks up the Cova declaration and includes its dependencies before the import. Native library declarations still require their native headers.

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

Annotations and processors **only run at build time**. The application links generated C++ and handwritten C++; it does not link `covac`, the annotation runner, or the annotation SDK. See [the architecture notes](docs/ARCHITECTURE.md).

## Current boundaries

Cova intentionally prioritizes declaration organization over a complete C++ semantic model. Complex template definitions and specialization matching are left to the native C++ compiler; the Cova declaration parser may not accept all valid C++ constructs. For complex type declarators, use `using` aliases (or handwritten C++ headers) when practical. There is **no implicit partial-class merging**. Generating or inserting raw code does not bypass native C++ type or header requirements.

The test suite covers core generation, metadata querying, circular references, SDK compatibility, and CMake integration. Real Android/WebAssembly/Windows pipelines and Godot C++ linkage are not yet fully validated. Please report a minimal reproducer for any unsupported declaration.

## Project resources

- [Examples](examples) · [Architecture](docs/ARCHITECTURE.md) · [Changelog](CHANGELOG.md)
- [Contribution guide](CONTRIBUTING.md) · [Issue tracker](https://github.com/hongyaohongyao/Cova/issues)
- [cppfront](https://github.com/hsutter/cppfront), [godot-cpp](https://github.com/godotengine/godot-cpp) — useful references for interoperability-focused compiler projects and project documentation; Cova is independent of both.

## License

Cova is distributed under the [MIT License](LICENSE). Contributions are welcome—see [CONTRIBUTING.md](CONTRIBUTING.md).
