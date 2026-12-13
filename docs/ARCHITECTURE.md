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

- Read generated paths from `cova-outputs.txt` after transpilation. Header-only units omit the source file by default. The CMake helper requests `--fixed-cpp-outputs` for its configure-time source list.
- Each detail header includes its own unit's forward declarations, including qualified friends. Type dependencies distinguish pointer uses from nested names and by-value fields. A complete definition required by a field takes precedence over a forward declaration.

- Annotation SDK headers are only used when building the **host** processor program.
- Generated C++ and handwritten C++ are built together; neither has a mandatory dependency on the SDK or `covac` binary at app runtime.
- Keep a separate code-generation output tree **per target**, so targets don't overwrite each other's generated files.
- Use a pinned Git submodule commit in downstream projects for reproducible builds.

See [the subproject example](../examples/subproject/README.md) and [contribution guide](../CONTRIBUTING.md) for practical commands.

## Declaration and definition ordering

- A comma-separated data declaration creates a declaration per name. The shared type is reused but each pointer, array suffix and initializer belongs to its own declarator. Annotations apply to each name. For example, `int *p, n;` declares one pointer and one integer.
- Nested classes and structs get forward declarations at their original access level. Keep nested definitions before by-value uses. Write methods in the class. Out-of-line member and free function definitions use the qualified source name. Namespaced definitions use trailing return types to keep class aliases visible. Function dependencies use the qualified name as an overload-set key. Class friendship does not require the complete friend type. Nested annotations are not yet a separate processor API.
- Public variables and types share a dependency graph. A declaration's own name (for example `Mode` in `enum class Mode`) is not a prerequisite. Initializers and enum values can require constants from other units. For implementation definitions, covac orders direct references between variables within one translation unit, including file-local variables. This cannot guarantee dynamic initialization order between translation units or infer reads hidden behind calls. Use constexpr where possible.
- Template declarations and definitions remain in headers. For an implementation-only nested type, define `struct Owner::State { ... };` at file scope in the same namespace after the owner. covac emits it before the out-of-line member functions. Declare it inside the owner if its access differs from the default.
- Write public declarations and preprocessor directives directly. Use `@private_scope { ... }` for native implementation code after the unit header. Keep conditional groups balanced within each private block. Templates, inline bodies and class layouts must see their dependencies via public includes.
- Ordinary declaration-level directives preserve order within the unit, including packing pragmas. Function-body directives stay in the body. The target preprocessor expands macros. Keep declarations syntactically complete across branches. covac does not interpret macro-generated C++ or resolve overloads by argument type.

### Implementation preamble

A file or namespace scope anonymous namespace is emitted as C++ in the current implementation file. A scoped @private_scope { ... } block emits its contents in the enclosing namespace without introducing another scope. Private directives, helpers and anonymous namespaces share an ordered stream after the unit header and before inferred implementation dependencies and emitted definitions. Helpers are native C++ and do not enter the public dependency graph or processor metadata. Include their dependencies explicitly. To give a helper internal linkage, use an anonymous namespace or static.
