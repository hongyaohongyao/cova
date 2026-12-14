# Cova grammar

Normal builds use the checked-in ABI 14 parser and Tree-sitter runtime 0.25.0. No Node installation is required to build covac.

For grammar changes, run `npm install --legacy-peer-deps` then `npm run generate` here with tree-sitter-cli 0.25.10. The scanner is copied from tree-sitter-cpp 0.23.4 with the external scanner symbol prefix changed from tree_sitter_cpp to tree_sitter_cova. Preserve both upstream licenses when updating.

Application annotations use a generic name and optional argument list. Adding a processor for another name does not require regeneration. Structural changes to the grammar do.

Upstream 0.23.4 reports ERROR or MISSING on these declarations. Keep them covered when rebasing the grammar.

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
