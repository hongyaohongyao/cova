# Cova architecture (v0.8.5)

[README](../README.md) · [简体中文](../README.zh-CN.md) · [日本語](../README.ja.md)

Cova is an **experimental source-to-source front end**, not an alternate C++ code generator or compiler backend. Its responsibilities are limited to organizing declarations, interpreting `@` metadata, running host-side processors, and emitting native C++.

## Build targets

| Target | Language standard | Runs on | Included in app? |
| --- | --- | --- | --- |
| `covac` | C++20 | Build host | No |
| Annotation SDK / `cova::Processor` | C++11 minimum | Build host | No |
| Generated `.hpp`/`.cpp` | Project standard (C++11-compatible when inputs allow it) | Target | Yes |
| Handwritten `src/cpp` | Project standard | Target | Yes |

When imported as a subproject, the build adds `covac` as a prerequisite of the application's code-generation step. Cross-compilation must build `covac` with a separate **host-native** toolchain.

## Source layout

```text
src/annotation/  host-side processors and helper code
src/cova/        Cova declarations and business logic
src/cpp/         ordinary C++ headers and implementation
```

Generated public headers preserve the relative path under `src/cova`:

```text
src/cova/game/Player.cova  →  <game/Player.hpp>
                            →  <game/Player.fwd.hpp>
                            →  generated src/game/Player.cpp
```

The include roots omit both the `cova/` and `cpp/` language directories. Generated and handwritten public headers must not collide.

## Compiler phases

1. **Lex and collect** .cova declarations, named types, namespaces, base lists, functions, data fields and annotation dictionaries. The parser keeps source ranges and original snippets rather than constructing a complete C++ expression AST.
2. **Construct metadata** (`cova::Class`, `Field`, `Method`, `TypeRef`, `Annotation`). Source buffers are owned by the Snapshot/SourceManager; declarations expose `spelling()` via a non-owning source span view.
3. **Build and run processors** for `src/annotation/` using a host C++ compiler. Processors read a project snapshot and emit changes (new declarations, units or raw-position inserts).
4. **Merge changes**, validate and resolve declaration visibility and common dependencies, then generate standard C++ public headers, forward headers, implementation files and internal `detail/` type headers as necessary.
5. **Compile and link** generated C++ plus handwritten C++ with the project's native toolchain. Annotation host objects do not enter the application.

Generated text can be inspected under the build tree. A Processor submitting `insertCpp()` raw fragments is responsible for ensuring they form valid C++ and have the necessary includes; raw fragments do not acquire special language semantics.

## Type metadata boundaries

Cova tracks useful source-level information and basic declaration relationships. It does **not** fully reproduce Clang's type system or implement full C++ template instantiation, overload resolution, constexpr evaluation or arbitrary declarator parsing.

- Prefer conventional C++ declarations in `.cova` files.
- Define complex types in handwritten `.hpp` files and refer to them using `using` aliases where practical.
- Template libraries remain native C++; the Cova toolchain is intended to coexist with them.
- There is currently no implicit partial-class merging across files.

## Integration contracts

- Annotation SDK headers are only used when building the **host** processor program.
- Generated C++ and handwritten C++ are built together; neither has a mandatory dependency on the SDK or `covac` binary at app runtime.
- Keep a separate code-generation output tree **per target**, so targets don't overwrite each other's generated files.
- Use a pinned Git submodule commit in downstream projects for reproducible builds.

See [the subproject example](../examples/subproject/README.md) and [contribution guide](../CONTRIBUTING.md) for practical commands.
