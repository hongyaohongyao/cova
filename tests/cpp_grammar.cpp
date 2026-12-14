#include <tree_sitter/api.h>
#include <cstdio>
#include <cstring>

extern "C" const TSLanguage* tree_sitter_cova();

int main() {
    TSParser* parser = ts_parser_new();
    if (!ts_parser_set_language(parser, tree_sitter_cova())) return 2;
    const char* cases[] = {
        "struct S { unsigned : 0; };",
        "struct S { int Item::*field = &Item::n; };",
        "struct S { int (Item::*read)(int) const = &Item::get; };",
        "void reject(int) = delete;",
        "struct S { unsigned seen : 1 + 2 = 3; };",
        "int read(int [2][4] = nullptr);",
    };
    int failures = 0;
    for (const char* code : cases) {
        TSTree* tree = ts_parser_parse_string(parser, nullptr, code, static_cast<uint32_t>(std::strlen(code)));
        if (!tree || ts_node_has_error(ts_tree_root_node(tree))) {
            std::fprintf(stderr, "C++ grammar regression: %s\n", code);
            ++failures;
        }
        ts_tree_delete(tree);
    }
    ts_parser_delete(parser);
    return failures;
}
