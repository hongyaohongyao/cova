# Annotating `using` and `typedef` aliases

An annotation belongs to the *alias declaration*, not its target type:

```cpp
struct Player { int health = 100; };

#Serializable(version = 1)
using Character = Player;

#Callback
using AttackFn = void (*)(Player&, int);

#Serializable(version = 2)
typedef Player Actor;
```

The SDK exposes each alias independently through `cova::Class` metadata, identified by
its namespace-qualified name (`game::Character`, `game::Actor`, `game::AttackFn`).
All aliases report `cls.kind == cova::ClassKind::Alias`. Their `fields`, `methods`,
and `bases` are empty. `cls.spelling()` returns the entire source declaration,
including its annotation(s). The target `Player` does not inherit alias annotations.

```cpp
for (const auto& cls : ctx.classes("Serializable")) {
    if (cls.kind == cova::ClassKind::Alias) {
        // classifies only the alias declaration
    }
}
```

Use `ctx.addDeclaration(alias.qualified, code)` to generate a declaration into
an alias's source file and namespace, or use `ctx.insertCpp(alias.before(), code)`
to insert raw C++ before its definition. `ctx.addMember` continues to require a
real `class` or `struct`. The C++ target still sees genuine aliases; Cova does
not synthesize new C++ classes for them, and does not propagate alias attributes.

`using namespace ns;` and `using ns::Type;` are *not* type aliases and cannot be
annotated. No template instantiation or type-desugaring is performed by the
annotation system. Example: `cmake -S examples/alias_annotation -B build-alias`.
