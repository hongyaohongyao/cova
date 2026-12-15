#include "processor/detail/builtins.hpp"
#include "SourceContext.hpp"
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
            if (found != subjects.end()) {
                // Nested types are wrapped in a field declaration with the same start.
                auto wrapper = ts_node_parent(n);
                if (!found->second || (ts_node_symbol(wrapper) == symbol("field_declaration") &&
                    ts_node_is_null(field(wrapper, "declarator")) && ts_node_eq(n, field(wrapper, "type"))))
                    found->second = id;
            }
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
    auto parent = ts_node_parent(tag);
    if (ts_node_symbol(parent) == symbol("annotation_block"))
        return parent;
    auto n = ts_node_next_named_sibling(tag);
    while (!ts_node_is_null(n) && (ts_node_is_extra(n) || ts_node_symbol(n) == symbol("annotation")))
        n = ts_node_next_named_sibling(n);
    return n;
}
} // namespace
void apply_patch(SourceContext &c, uint32_t begin, const Patch &patch) {
    auto it = std::lower_bound(c.tags.begin(), c.tags.end(), begin,
                               [](Node n, uint32_t pos) { return ts_node_start_byte(n) < pos; });
    if (it == c.tags.end() || ts_node_start_byte(*it) != begin)
        error(c.syntax.file, "invalid annotation handle");
    auto tag = *it;
    if (op::wraps(patch.kind)) {
        auto n = target(tag);
        if (ts_node_is_null(n))
            error(c.syntax.where(tag), "annotation needs a subject");
        auto &layers = c.layers[ts_node_start_byte(n)][begin];
        if (patch.kind == op::Begin) layers.push_back({patch.code, {}, false});
        else {
            if (layers.empty()) error(c.syntax.where(tag), "unmatched wrap");
            layers.back().after = patch.code;
            layers.back().joins_next = patch.kind == op::Continue;
        }
        return;
    }
    if (!c.directives.insert(begin).second)
        error(c.syntax.where(tag), "duplicate directive");
    if (patch.kind == op::Include)
        c.public_includes.insert(begin);
    c.replace(tag, patch.code);
}
// Retained function bodies and implementation-only sections are source slices.
// Materialize their block boundaries from the same wraps as structured declarations.
void bind_wraps(SourceContext &c) {
    for (auto &[pos, tags] : c.layers) {
        auto &wrap = c.wraps[pos];
        for (auto &[_, layers] : tags)
            for (auto &layer : layers) {
                wrap.before.push_back(layer.before);
                wrap.after.insert(wrap.after.begin(), layer.after);
                wrap.joins_next |= layer.joins_next;
            }
    }
    auto lines = [](const Strings &parts) {
        string out = "\n";
        for (auto &part : parts) if (!part.empty()) out += part + "\n";
        return out;
    };
    for (auto &item : c.subjects) {
        if (ts_node_symbol(item.node) != symbol("annotation_block")) continue;
        auto pos = ts_node_start_byte(item.node);
        if (c.implementation_scopes.contains(pos)) continue;
        auto body = field(item.node, "body");
        if (!c.wraps.contains(pos))
            error(c.syntax.where(item.node), "annotation needs a subject or a block processor");
        const auto &wrap = c.wraps.at(pos);
        c.replace(ts_node_child(body, 0), lines(wrap.before));
        c.replace(ts_node_child(body, ts_node_child_count(body) - 1), lines(wrap.after));
    }
}
void expand(SourceContext &c, string *snapshot) {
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
    const auto processors = cova::detail::processorList();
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
        using Role = cova::detail::AnnotationRole;
        auto role = Role::Attribute;
        for (const auto &processor : processors) {
            role = processor.role(name);
            if (role != Role::Attribute) break;
        }
        if (role == Role::Implementation)
            c.implementation_scopes.insert(ts_node_start_byte(tag));
        if (role == Role::Alternatives && (snapshot || (!ts_node_is_null(n) &&
                ts_node_symbol(n) != symbol("annotation_block"))))
            c.ordered_snapshot = true;
        if (!ts_node_is_null(n) && ts_node_symbol(n) == symbol("annotation_block"))
            continue;
        if (role == Role::Attribute) {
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
            for (const auto &entry : processors)
                entry.invoke(ctx);
        } catch (const std::exception &e) {
            error(c.syntax.file, e.what());
        }
        for (const auto &emission : ctx.patches()) {
            apply_patch(c, patch_offset(emission), emission);
        }
    }
    if (!snapshot) {
        finish_bindings(c);
        return;
    }
    for (auto tag : c.tags) c.replace(tag, "");
}

void finish_bindings(SourceContext &c) {
    bind_wraps(c);
    for (auto tag : c.tags)
        if (!c.directives.contains(ts_node_start_byte(tag)))
            c.replace(tag, "");
}
} // namespace covac::cst
