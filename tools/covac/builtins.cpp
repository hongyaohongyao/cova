#include "processor/detail/builtins.hpp"
#include "cst.hpp"
#include <sstream>

namespace covac::cst {
namespace {
struct Projection {
    cova::detail::SyntaxTree &tree;
    std::map<View, uint32_t> words;
    std::map<uint32_t, uint32_t> subjects;
    uint32_t word(View s) {
        auto [it, added] = words.emplace(s, uint32_t(words.size()));
        if (added)
            tree.names.emplace_back(s);
        return it->second;
    }
    void visit(TSTreeCursor &cursor, uint32_t parent = 0) {
        auto n = ts_tree_cursor_current_node(&cursor);
        auto fieldName = ts_tree_cursor_current_field_name(&cursor);
        auto id = uint32_t(tree.nodes.size() + 1);
        auto begin = ts_node_start_byte(n);
        tree.nodes.push_back({begin, ts_node_end_byte(n), parent, 0, word(ts_node_type(n)),
                              word(fieldName ? fieldName : ""),
                              uint32_t(ts_node_is_named(n)) | uint32_t(ts_node_is_extra(n)) << 1, 0});
        if (ts_node_symbol(n) == symbol("annotation"))
            tree.tags.push_back(id);
        if (parent && ts_node_is_named(n)) {
            auto found = subjects.find(begin);
            if (found != subjects.end() && !found->second)
                found->second = id;
        }
        if (ts_tree_cursor_goto_first_child(&cursor)) {
            do {
                visit(cursor, id);
            } while (ts_tree_cursor_goto_next_sibling(&cursor));
            ts_tree_cursor_goto_parent(&cursor);
        }
        tree.nodes[id - 1].next = uint32_t(tree.nodes.size() + 1);
    }
};
Node target(Node tag) {
    auto n = ts_node_next_named_sibling(tag);
    while (!ts_node_is_null(n) && (ts_node_is_extra(n) || ts_node_symbol(n) == symbol("annotation")))
        n = ts_node_next_named_sibling(n);
    return n;
}
} // namespace
void apply_patch(Context &c, uint32_t begin, const Patch &patch) {
    auto it = std::lower_bound(c.tags.begin(), c.tags.end(), begin,
                               [](Node n, uint32_t pos) { return ts_node_start_byte(n) < pos; });
    if (it == c.tags.end() || ts_node_start_byte(*it) != begin)
        error(c.syntax.file, "invalid annotation handle");
    auto tag = *it;
    if (patch.kind == 'A' || patch.kind == 'B') {
        auto n = target(tag);
        if (ts_node_is_null(n))
            error(c.syntax.where(tag), "annotation needs a subject");
        c.actions[ts_node_start_byte(n)].push_back([kind = patch.kind, code = patch.code](Decl &d) {
            (kind == 'B' ? d.inserts.before : d.inserts.after).push_back(code);
        });
        return;
    }
    if (patch.kind == 'E') {
        auto block = ts_node_parent(tag);
        if (ts_node_symbol(block) != symbol("annotation_block") || !c.directives.contains(begin))
            error(c.syntax.where(tag), "unmatched directive close");
        auto body = field(block, "body");
        c.replace(ts_node_child(body, ts_node_child_count(body) - 1), "\n" + patch.code + "\n");
        if (!patch.code.empty()) c.closes.emplace(begin, patch.code);
        return;
    }
    if (!c.directives.insert(begin).second)
        error(c.syntax.where(tag), "duplicate directive");
    if (patch.kind == 'H')
        c.public_includes.insert(begin);
    auto block = ts_node_parent(tag);
    if (patch.kind == 'P' && ts_node_symbol(block) == symbol("annotation_block")) {
        auto body = field(block, "body");
        c.replace(tag, "\n" + patch.code + "\n");
        c.replace(ts_node_child(body, 0), "");
    } else {
        c.replace(tag, patch.code);
    }
}
void expand(Context &c, string *snapshot) {
    if (!snapshot && c.tags.empty())
        return;
    cova::Snapshot project;
    if (!snapshot)
        project.sources->add(c.syntax.source);
    auto &tree = project.syntax.emplace_back();
    Projection projection{tree, {}, {}};
    for (const auto &s : c.subjects)
        projection.subjects.emplace(ts_node_start_byte(s.node), 0);
    auto cursor = ts_tree_cursor_new(c.syntax.root());
    projection.visit(cursor);
    ts_tree_cursor_delete(&cursor);
    std::map<uint32_t, Attachment *> subjects;
    for (auto &s : c.subjects)
        subjects.emplace(ts_node_start_byte(s.node), &s);
    for (size_t i = 0; i < c.tags.size(); ++i) {
        auto tag = c.tags[i];
        auto n = target(tag);
        auto found = ts_node_is_null(n) ? subjects.end() : subjects.find(ts_node_start_byte(n));
        if (found != subjects.end())
            tree.nodes.at(tree.tags.at(i) - 1).target = projection.subjects.at(found->first);
        const auto name = c.name(tag);
        // The snapshot index must allow alternative definitions before the processor round.
        if (cova::detail::DirectiveProcessor::positions().count(name)) {
            c.branches.insert(ts_node_start_byte(tag));
            if (snapshot) c.conditional_snapshot = true;
        }
        if (cova::detail::ObjectMacroProcessor::supports(name))
            c.branches.insert(ts_node_start_byte(tag));
        if (!cova::detail::syntaxAnnotation(name)) {
            if (found == subjects.end())
                error(c.syntax.where(tag), "annotation needs a subject");
            found->second->attributes.push_back(tag);
        }
    }
    if (snapshot) {
        std::ostringstream out;
        tree.write(out);
        *snapshot = std::move(out).str();
    } else {
        cova::Context ctx(c.syntax.file, project);
        try {
            for (const auto &entry : cova::detail::processorList())
                entry.invoke(ctx);
        } catch (const std::exception &e) {
            error(c.syntax.file, e.what());
        }
        for (const auto &emission : ctx.patches()) {
            auto offset = std::stoul(emission.target.substr(emission.target.find(':') + 1));
            apply_patch(c, uint32_t(offset), {emission.target, emission.code, emission.kind});
        }
    }
    for (auto tag : c.tags)
        if (!c.directives.contains(ts_node_start_byte(tag)))
            c.replace(tag, "");
}
} // namespace covac::cst
