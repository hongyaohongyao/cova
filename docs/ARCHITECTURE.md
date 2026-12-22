# Cova architecture (v2.0.0-dev)

[README](../README.md) · [简体中文](../README.zh-CN.md) · [日本語](../README.ja.md)

Cova is an **experimental source-to-source front end**, not an alternate C++ code generator or compiler backend. Its responsibilities are limited to organizing declarations, interpreting `#` metadata, running host-side processors, and emitting native C++.

## Build targets

| Target | Language standard | Runs on | Included in app? |
| --- | --- | --- | --- |
| `covac` | C++20 | Build host | No |
| Annotation SDK / `cova::Processor<T>` | C++11 minimum | Build host | No |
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

[How .hpp and .cpp splitting works · 匿名块与循环依赖](how_splitting_work.md)

1. **Parse each uncached Cova buffer once** with Tree-sitter. Collect CST subjects, their source ranges and attached annotations. Generated member fragments use a class context.
2. **Build the immutable SDK snapshot** from CST subjects and source buffers. Bind typed user arguments to declarations. Keep syntax annotations in the CST so paths and conditional expressions are never evaluated as host C++ arguments.
3. **Run one processor round**. The project compiler invokes the built-in and project processors sequentially on the same snapshot with separate patch buffers. After all invocations succeed, merge syntax edits, bind wrappers and directives to existing subjects, then merge SDK insertions and generated units. No processor sees another processor’s output in this round.
4. **Split definitions** after the changes have been applied. Record which projections each subject participates in and resolve class-local result types against the updated member lists.
5. **Resolve dependencies and emit C++**. Resolve structural references and imports, sort definitions, then assemble signatures and bodies from source ranges and emit public and forward headers, implementation files and internal type headers.
6. **Compile and link** generated and handwritten C++ with the native toolchain. Processor objects stay on the host.

Subject scopes retain their parent and wrap layers independently of the declaration indexes used for lookup. Both outputs project these same origins. A record owns its members in the declaration projection and becomes an anonymous, brace-free container in the implementation projection. Connected siblings are pruned together. Wrappers are ordered by source offset, so the order of processor registration does not determine nesting. Retained inline bodies and implementation-only source slices use the same layers at their CST boundaries. No processor runs during projection.

Generated text can be inspected under the build tree. A Processor submitting `insertCpp()` raw fragments is responsible for ensuring they form valid C++ and have the necessary includes; raw fragments do not acquire special language semantics.

## File cache

[FileCache](../tools/covac/cache/FileCache.hpp) stores one local record per business source under `<output>/.covac-cache/`. The generated-file manifest excludes these records. Delete the cache directory to force a fresh parse. The CLI reports input hits and misses, excluding processor-generated units.

The stable `covac-cache` marker identifies compiler-owned files. Rebuilding covac invalidates records through the executable stamp without a manual format version. Legacy numbered records can be replaced or pruned, but are never deserialized.

A hit requires the same source path, last-write time and byte size, the same compiler executable path, last-write time and size, and the same annotation mode. Source bytes are read for range projection but are never hashed. A same-size edit with the original timestamp restored can therefore be missed. The binary payload has a separate integrity check. Missing or invalid records trigger parsing. Removed inputs are pruned on the next successful scan.

[Archive](../tools/covac/cache/Archive.hpp) stores file-local subjects and imports before type indexing. It restores document references, block identity and declaration positions for the current input order. In project mode it also stores the SDK CST projection and [annotation coordinates](../tools/covac/model/BindingData.hpp). The raw Tree-sitter tree can be released immediately after extraction. Each invocation still indexes types, runs project processors, plans dependencies and renders outputs. CMake and SCons continue to own native compilation.

## Ownership across phases

[Compiler.cpp](../tools/covac/Compiler.cpp) shows the phase order. Trace a method through these boundaries:

- [SubjectBuilder](../tools/covac/syntax/SubjectBuilder.hpp) maps the CST to a subject. [Declarations](../tools/covac/syntax/Declarations.hpp) captures byte ranges and consults [Placement](../tools/covac/split/Placement.hpp) to decide whether the body can move.
- The compiler owns the editable project. Each processor receives a read-only [snapshot](../tools/covac/processor/model/Snapshot.hpp). Both use the same [type fields](../tools/covac/processor/model/TypeData.hpp) and [patch format](../tools/covac/processor/detail/patch.hpp). Only [Apply](../tools/covac/processor/Apply.cpp) merges host changes into the project.
- [Parser](../tools/covac/syntax/Parser.cpp) binds edits to original byte coordinates in [SourceDocument](../tools/covac/model/SourceRange.hpp). Source buffers outlive the CST. Existing declarations keep their indexes, including skipped directive slots. Only new Cova fragments need another parse. Final type resolution sees newly inserted members.
- [Projection](../tools/covac/emit/Projection.cpp) reads ranges with their ordered edits and assembles output text. SDK strings such as method signatures are read separately for the pre-edit snapshot. They are never used as the generated C++.
- [Splitter](../tools/covac/split/Splitter.cpp) marks nested return types that require qualification. [Planner](../tools/covac/dependency/Planner.cpp) determines what each output needs. [Projection](../tools/covac/emit/Projection.cpp) retains class wrappers around the method even when the class itself has no implementation text.

## Adding a rule

| Responsibility | Registration point | Input |
| --- | --- | --- |
| Map grammar symbols to Cova roles | [Schema.hpp](../tools/covac/syntax/Schema.hpp) | Tree-sitter symbol IDs, bound once per grammar |
| Project a declaration or a reference | [SubjectBuilder](../tools/covac/syntax/SubjectBuilder.hpp) | A role and CST fields, including the declarator chain |
| Expand a built-in annotation | [SDK built-ins](../tools/covac/processor/detail/builtins.hpp) | Annotation nodes in source order |
| Add a project-specific annotation | [Processor SDK](../tools/covac/processor/annotation.hpp) | An immutable project snapshot |
| Change phase order | [Compiler.cpp](../tools/covac/Compiler.cpp) | The project and explicit phase results |
| Plan dependencies, render or write files | [Planner](../tools/covac/dependency/Planner.cpp), [Emitter](../tools/covac/emit/Emitter.cpp), [FileWriter](../tools/covac/emit/FileWriter.cpp) | Subject references, unit plans and rendered files respectively |

The compiler schedules its compilation stages statically. Annotation rules implement the same `cova::Processor<T>` interface. [The bridge](../tools/covac/syntax/Bindings.cpp) projects the original Tree-sitter tree into preorder records with source byte ranges, field names and links. [Execute.cpp](../tools/covac/processor/Execute.cpp) moves these records into the in-memory SDK snapshot and iterates the registry once. The combined SDK snapshot stays in memory.

## Project compiler

Build with `cmake -S path/to/cova -B build -DCOVA_TOOL_ONLY=ON -DCOVA_ANNOTATION_ROOT=/absolute/path/to/src/annotation` and `cmake --build build --target covac --config Release`. The project-specific `covac transpile <project> -o <output>` reads business files only at runtime.

[Processors.cmake](../cmake/Processors.cmake) links one translation unit per native processor source with the compiler core. The generated entry records relative file names. Static registration runs before main, so only build processors you trust. A change to a processor recompiles its affected objects and relinks the compiler. Changing a .cova input triggers generation only. The SDK exposes annotation literals as data and unevaluated expressions as `cova::Expression`. Processor code must explicitly interpret expressions it understands.

Native headers supply shared types and helpers. Cova business sources remain separate from the host. Generated fragments cannot introduce new user annotations and use built-ins in process.

A [Subject](../tools/covac/model/Subject.hpp) carries a typed declaration kind. Its references, alias targets and imports carry a Name with a global flag and ordered identifier segments. For example, `::lib /* comment */ :: Item` has segments `lib` and `Item` and starts at global scope. Resolution walks parent scopes by removing a segment. Strings are produced for symbol table keys, SDK display and output. The original source buffers preserve spelling and comments independently.

Node forms describe syntax. Lexical terminals such as the primitive type `void` and the number `0` are classified by exact token value where the grammar supplies no finer node. Do not infer scopes from the spelling of an expression or recover declarators by scanning output strings. Add a grammar field if a new rule needs an unavailable syntax boundary.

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
- The grammar inherits tree-sitter-cpp. The CST supplies source ranges and annotation arguments. Built-in processors lower includes and conditions. The splitter and dependency planner consume structured declarations without re-lexing the source. All annotation processors can read the original CST and declaration metadata in the project round. See [the grammar](../grammar/README.md).
- Use annotation syntax in every Cova scope. Only the emitted C++ uses preprocessor directives.

A file or namespace scope anonymous namespace is emitted as C++ in the current implementation file. A scoped #private_scope { ... } block emits its contents in the enclosing namespace without introducing another scope. Private directives, helpers and anonymous namespaces share an ordered stream after the unit header and before inferred implementation dependencies and emitted definitions. Helpers are native C++ and do not enter the public dependency graph or processor metadata. Include their dependencies explicitly. To give a helper internal linkage, use an anonymous namespace or static.
