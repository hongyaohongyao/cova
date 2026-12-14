#include "cst.hpp"

namespace covac::cst {
namespace {
void include(Context &c, Node n) {
    auto args = field(n, "arguments");
    if (ts_node_is_null(args) || ts_node_named_child_count(args) != 1)
        error(c.syntax.where(n), "expected #include(\"path\")");
    auto literal = ts_node_named_child(args, 0);
    if (ts_node_symbol(literal) != symbol("string_literal") || ts_node_named_child_count(literal) != 1 ||
        ts_node_symbol(ts_node_named_child(literal, 0)) != symbol("string_content") ||
        View(ts_node_type(ts_node_child(literal, 0))) != R"(")")
        error(c.syntax.where(n), "expected a plain include path");
    const auto path = c.syntax.text(ts_node_named_child(literal, 0));
    if (path.empty() || path.find_first_of("\r\n<>") != View::npos)
        error(c.syntax.where(n), "expected a nonempty literal include path using /");
    c.directives.insert(ts_node_start_byte(n));
    c.public_includes.insert(ts_node_start_byte(n));
    c.replace(n, "#include <" + string(path) + ">");
}
void private_scope(Context &c, Node n) {
    if (ts_node_symbol(ts_node_parent(n)) != symbol("annotation_block") ||
        !ts_node_is_null(field(n, "arguments")))
        error(c.syntax.where(n), "expected #private_scope { ... }");
    c.replace(n, "");
}
void forbidden(Context &c, Node n) {
    error(c.syntax.where(n), "unsupported directive #" + c.name(n));
}
struct Branch {
    Node parent;
    bool ended = false;
};
struct Processors {
    Context &c;
    vector<Branch> stack;
    std::map<uint32_t, size_t> by_start;
    using Rule = std::function<void(Node)>;
    std::map<string, Rule> rules;

    enum class Position { open, alternate, fallback, close };
    void conditional(Node n, Position pos) {
        auto args = field(n, "arguments");
        const bool empty = pos == Position::fallback || pos == Position::close;
        if (ts_node_is_null(args) || ts_node_named_child_count(args) != (empty ? 0u : 1u))
            error(c.syntax.where(n), "wrong arguments for #" + c.name(n));
        auto value = empty ? View{} : c.syntax.text(ts_node_named_child(args, 0));
        if (value.find_first_of("\r\n") != View::npos)
            error(c.syntax.where(n), "expected a single line condition");
        c.directives.insert(ts_node_start_byte(n));
        auto parent = ts_node_parent(n);
        if (pos == Position::open)
            stack.push_back({parent});
        else if (stack.empty() || !ts_node_eq(stack.back().parent, parent))
            error(c.syntax.where(n), "unmatched conditional directive");
        else if (pos == Position::close)
            stack.pop_back();
        else if (stack.back().ended)
            error(c.syntax.where(n), "conditional branch after #else()");
        else
            stack.back().ended = pos == Position::fallback;
        c.replace(n, "#" + c.name(n) + (empty ? "" : " " + string(value)));
    }
    explicit Processors(Context &ctx) : c(ctx) {
        rules["Pack"] = [this](Node n) { pack(n); };
        rules["include"] = [this](Node n) { include(c, n); };
        rules["private_scope"] = [this](Node n) { private_scope(c, n); };
        for (auto key : {"define", "undef", "pragma", "error", "warning", "line"})
            rules[key] = [this](Node n) { forbidden(c, n); };
        for (auto key : {"if", "ifdef", "ifndef"})
            rules[key] = [this](Node n) { conditional(n, Position::open); };
        rules["elif"] = [this](Node n) { conditional(n, Position::alternate); };
        rules["else"] = [this](Node n) { conditional(n, Position::fallback); };
        rules["endif"] = [this](Node n) { conditional(n, Position::close); };
    }
    Attachment &subject(Node tag) {
        auto target = ts_node_next_named_sibling(tag);
        while (!ts_node_is_null(target) &&
               (ts_node_is_extra(target) || ts_node_symbol(target) == symbol("annotation")))
            target = ts_node_next_named_sibling(target);
        if (ts_node_is_null(target) || !by_start.contains(ts_node_start_byte(target)))
            error(c.syntax.where(tag), "annotation needs a subject");
        return c.subjects.at(by_start.at(ts_node_start_byte(target)));
    }
    void pack(Node tag) {
        auto args = field(tag, "arguments");
        static const std::set<View> sizes{"1", "2", "4", "8", "16"};
        if (ts_node_is_null(args) || ts_node_named_child_count(args) != 1 ||
            !sizes.contains(c.syntax.text(ts_node_named_child(args, 0))))
            error(c.syntax.where(tag), "#Pack requires a power of two from 1 to 16");
        auto size = string(c.syntax.text(ts_node_named_child(args, 0)));
        auto target = subject(tag).node;
        auto kind = ts_node_symbol(target);
        if (kind != symbol("class_specifier") && kind != symbol("struct_specifier"))
            error(c.syntax.where(tag), "#Pack requires a record");
        c.actions[ts_node_start_byte(target)].push_back([size](Decl &d) {
            d.inserts.before.push_back("#pragma pack(push, " + size + ")");
            d.inserts.after.push_back("#pragma pack(pop)");
        });
        c.replace(tag, "");
    }
    void bind(Node tag) {
        subject(tag).attributes.push_back(tag);
        c.replace(tag, "");
    }
    void run() {
        for (size_t i = 0; i < c.subjects.size(); ++i)
            by_start.emplace(ts_node_start_byte(c.subjects[i].node), i);
        // Tree traversal supplies source order, including nested conditional groups.
        for (auto tag : c.tags) {
            auto it = rules.find(c.name(tag));
            if (it != rules.end())
                it->second(tag);
            else
                bind(tag);
        }
        if (!stack.empty())
            error(c.syntax.file, "unclosed conditional directive");
    }
};
} // namespace
void expand(Context &c) {
    Processors(c).run();
}
} // namespace covac::cst
