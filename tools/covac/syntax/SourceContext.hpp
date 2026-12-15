#pragma once
#include "Compiler.hpp"
#include <algorithm>
#include <functional>
#include <memory>
#include <string_view>
#include <tree_sitter/api.h>

extern "C" const TSLanguage *tree_sitter_cova();

namespace covac::cst {
using Node = TSNode;
using View = std::string_view;
using Symbol = TSSymbol;

struct Tree {
    const string source;
    const string file;
    std::unique_ptr<TSParser, decltype(&ts_parser_delete)> parser{ts_parser_new(), ts_parser_delete};
    std::unique_ptr<TSTree, decltype(&ts_tree_delete)> tree{nullptr, ts_tree_delete};

    Tree(const string &text, const string &path) : source(text), file(path) {
        if (source.size() > UINT32_MAX || !ts_parser_set_language(parser.get(), tree_sitter_cova()))
            error(file, "unsupported file size or parser ABI");
        tree.reset(ts_parser_parse_string(parser.get(), nullptr, source.data(), uint32_t(source.size())));
        if (!tree)
            error(file, "Tree-sitter parsing failed");
    }
    Node root() const { return ts_tree_root_node(tree.get()); }
    View text(Node n) const {
        if (ts_node_is_null(n))
            return {};
        return View(source).substr(ts_node_start_byte(n), ts_node_end_byte(n) - ts_node_start_byte(n));
    }
    string where(Node n) const {
        const auto p = ts_node_start_point(n);
        return file + ":" + std::to_string(p.row + 1) + ":" + std::to_string(p.column + 1);
    }
};
inline Node field(Node n, View name) {
    return ts_node_child_by_field_name(n, name.data(), uint32_t(name.size()));
}
inline Symbol symbol(View name) {
    return ts_language_symbol_for_name(tree_sitter_cova(), name.data(), uint32_t(name.size()), true);
}
struct Attachment {
    Node node;
    vector<Node> attributes;
};
struct Edit {
    uint32_t begin, end;
    string replacement;
};

// The CST owns every extent. No source line scanning or keyword tokenizer.
class SourceContext {
  public:
    Tree syntax;
    vector<Attachment> subjects;
    vector<Node> tags;
    bool ordered_snapshot = false;
    std::set<size_t> public_includes, directives, implementation_scopes;
    // Key wraps by tag position so nesting is independent of processor registration order.
    struct Layer { string before, after; bool joins_next = false; };
    std::map<size_t, std::map<size_t, vector<Layer>>> layers;
    std::map<size_t, Subject::Wrap> wraps;
    vector<Edit> edits;
    // CST coordinates always refer to the input. Only emitted text grows.
    std::map<size_t, size_t> growth;
    size_t translated(size_t offset) const {
        auto it = growth.upper_bound(offset);
        return offset + (it == growth.begin() ? 0 : std::prev(it)->second);
    }
    explicit SourceContext(const string &s, const string &file) : syntax(s, file) {}
    void replace(Node n, string text) {
        // Preserve byte offsets and line numbers for SDK source ranges.
        auto original = syntax.text(n);
        for (size_t i = text.size(); i < original.size(); ++i)
            text += original[i] == '\n' ? '\n' : ' ';
        edits.push_back({ts_node_start_byte(n), ts_node_end_byte(n), std::move(text)});
    }
    string apply() {
        std::sort(edits.begin(), edits.end(), [](const auto &a, const auto &b) { return a.begin < b.begin; });
        string out;
        growth.clear();
        size_t previous = 0;
        for (const auto &edit : edits) {
            if (edit.begin < previous)
                error(syntax.file, "overlapping processor edits");
            out.append(syntax.source, previous, edit.begin - previous);
            out += edit.replacement;
            previous = edit.end;
            if (edit.replacement.size() > edit.end - edit.begin)
                growth[previous] = out.size() - previous;
        }
        return out.append(syntax.source, previous);
    }
    string name(Node n) const { return string(syntax.text(field(n, "name"))); }
    void collect(Node n) {
        if (ts_node_is_error(n) || ts_node_is_missing(n))
            error(syntax.where(n), "invalid Cova syntax near " + string(syntax.text(n).substr(0, 48)));
        const auto handler = collectors.find(ts_node_symbol(n));
        if (handler != collectors.end())
            handler->second(*this, n);
        for (uint32_t i = 0; i < ts_node_child_count(n); ++i)
            collect(ts_node_child(n, i));
    }
    using Handler = void (*)(SourceContext &, Node);
    static void subject(SourceContext &c, Node n) { c.subjects.push_back({n, {}}); }
    static void declaration(SourceContext &c, Node n) {
        auto cursor = ts_node_child_count(n);
        unsigned names = 0;
        for (uint32_t i = 0; i < cursor; ++i) {
            auto key = ts_node_field_name_for_child(n, i);
            names += key && View(key) == "declarator";
        }
        if (names > 1) {
            for (auto parent = ts_node_parent(n); !ts_node_is_null(parent); parent = ts_node_parent(parent)) {
                if (ts_node_symbol(parent) == symbol("compound_statement"))
                    return subject(c, n);
            }
        }
        if (names > 1)
            error(c.syntax.where(n), "declare one entity per declaration");
        subject(c, n);
    }
    static void reject(SourceContext &c, Node n) {
        error(c.syntax.where(n), "native preprocessor input is not Cova syntax");
    }
    // Grammar extensions in argument lists are only legal within an annotation.
    static void operand(SourceContext &c, Node n) {
        if (c.tags.empty() || ts_node_end_byte(c.tags.back()) < ts_node_end_byte(n))
            error(c.syntax.where(n), "expected annotation context");
    }
    static void annotation(SourceContext &c, Node n) { c.tags.push_back(n); }
    inline static const std::map<Symbol, Handler> collectors{{symbol("annotation"), annotation},
                                                             {symbol("annotation_operand"), operand},
                                                             {symbol("declaration"), declaration},
                                                             {symbol("field_declaration"), declaration},
                                                             {symbol("function_definition"), subject},
                                                             {symbol("class_specifier"), subject},
                                                             {symbol("struct_specifier"), subject},
                                                             {symbol("enum_specifier"), subject},
                                                             {symbol("template_declaration"), subject},
                                                             {symbol("alias_declaration"), subject},
                                                             {symbol("type_definition"), subject},
                                                             {symbol("compound_statement"), subject},
                                                             {symbol("annotation_block"), subject},
                                                             {symbol("preproc_def"), reject},
                                                             {symbol("preproc_function_def"), reject},
                                                             {symbol("preproc_if"), reject},
                                                             {symbol("preproc_ifdef"), reject},
                                                             {symbol("preproc_call"), reject},
                                                             {symbol("preproc_include"), reject}};
};

inline uint32_t patch_offset(const Patch &patch) {
    return static_cast<uint32_t>(std::stoul(patch.target.substr(patch.target.find(':') + 1)));
}
void finish_bindings(SourceContext &);
void expand(SourceContext &, cova::detail::SyntaxTree *snapshot);
void apply_patch(SourceContext &, uint32_t, const Patch &);
} // namespace covac::cst
