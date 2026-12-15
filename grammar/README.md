# Cova grammar

Normal builds use the checked-in ABI 14 parser and Tree-sitter runtime 0.25.0. No Node installation is required to build covac.

## Regenerate without Node.js

Use Python 3 and tree-sitter-cli 0.27.3. From the repository root run

```sh
git submodule update --init third_party/tree-sitter-cpp
python grammar/generate.py
```

An optional first argument specifies the CLI executable. The script downloads tree-sitter-c once using the submodule lockfile, verifies SHA-512 and caches the archive. The CLI runs the grammar with its built-in QuickJS. The scanner comes from the pinned submodule with the external symbol prefix changed to tree_sitter_cova.

## Upgrade policy

- Keep [tree-sitter-cpp](../third_party/tree-sitter-cpp) unmodified. The gitlink pins master at a reviewed commit.
- [cpp.js](cpp.js) contains only C++ fixes adapted from [PR 375](https://github.com/tree-sitter/tree-sitter-cpp/pull/375) and [PR 386](https://github.com/tree-sitter/tree-sitter-cpp/pull/386), plus unnamed bit-fields, functional decltype conversions and pointer-to-member calls. The unrelated C++26 changes and abstract type-id extensions are excluded.
- [grammar.js](grammar.js) contains only Cova syntax. Processor names do not require parser regeneration.
- On upgrade, drop upstreamed overrides and run [the CST checks](../tests/cpp_grammar.cpp) and the integration suite. Update the licenses for changed upstream sources.

Keep upstream dynamic precedence for plain qualified names. In `ReadFile in(save_paths::normalize_source_io_path(path), true);` the initializer must contain a call, not a parameter declaration. The hidden template head preserves the alternative for `std::make_shared<std::vector<Ptr<T>>>()` while parsing nested arguments. The completed function cancels its head bonus. Template types receive their own preference. Check CST shape as well as syntax errors when rebasing.

Upstream c009222 reports ERROR or MISSING on these declarations. Keep them covered when rebasing the grammar.

```cpp
struct Item { int n; int get(int) const; };
struct Fields {
    unsigned : 0;
    unsigned seen : 1 + 2 = 3;
    int Item::*field = &Item::n;
    int (Item::*read)(int) const = &Item::get;
};
void reject(int) = delete;
int read(int [2][4] = nullptr);
```
