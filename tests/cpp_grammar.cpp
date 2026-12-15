#include <tree_sitter/api.h>
#include <cstdio>
#include <cstdlib>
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
        "struct S { List<Ptr<MotionEvent>> events = std::make_shared<std::vector<Ptr<MotionEvent>>>(); };",
        "void f() { auto x = std::clamp(from.dot(to), decltype(from.dot(to))(-1), decltype(from.dot(to))(1)); }",
        "void f() { (self->*resume)(state); }",
        "extern \"C\" int fn(int x) { return x; }",
        "void f() { auto value = (a >> b) > c; }",
        "void f() { auto value = ns::a < b && c > d; }",
        "void f() { auto value = ns::f<(8 >> 2)>(); }",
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
    // Both interpretations can be error-free. Check the selected CST.
    const struct { const char* code; const char* expected; } shapes[] = {
        {"void f(){ReadFile in(save_paths::normalize_source_io_path(path), true);}",
         "(argument_list (call_expression function: (qualified_identifier"},
        {"struct S { List<Ptr<T>> v = std::make_shared<std::vector<Ptr<T>>>(); };",
         "default_value: (call_expression function: (qualified_identifier"},
        {"void f(){ auto x = ns::a < b && c > d; }", "value: (binary_expression"},
    };
    for (const auto& test : shapes) {
        auto* tree = ts_parser_parse_string(parser, nullptr, test.code, static_cast<uint32_t>(std::strlen(test.code)));
        char* shape = tree ? ts_node_string(ts_tree_root_node(tree)) : nullptr;
        if (!shape || ts_node_has_error(ts_tree_root_node(tree)) || !std::strstr(shape, test.expected)) {
            std::fprintf(stderr, "Unexpected CST for %s: %s\n", test.code, shape ? shape : "(null)");
            ++failures;
        }
        std::free(shape);
        ts_tree_delete(tree);
    }
    ts_parser_delete(parser);
    return failures;
}
