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
Node target(Node tag, const std::set<uint32_t> &standalone) {
    auto parent = ts_node_parent(tag);
    if (ts_node_symbol(parent) == symbol("annotation_block"))
        return parent;
    auto n = ts_node_next_named_sibling(tag);
    while (!ts_node_is_null(n) && (ts_node_is_extra(n) ||
           (ts_node_symbol(n) == symbol("annotation") && !standalone.contains(ts_node_start_byte(n)))))
        n = ts_node_next_named_sibling(n);
    return n;
}
} // namespace
void apply_patch(BindingData &c, uint32_t begin, const Patch &patch) {
    auto it = std::lower_bound(c.annotations.begin(), c.annotations.end(), begin,
                               [](const auto &tag, uint32_t pos) { return tag.begin < pos; });
    if (it == c.annotations.end() || it->begin != begin)
        error(c.file, "invalid annotation handle");
    if (op::wraps(patch.kind)) {
        if (it->target == UINT32_MAX)
            error(it->location, "annotation needs a subject");
        auto &layers = c.layers[it->target][begin];
        if (patch.kind == op::Begin) layers.push_back({patch.code, {}, false});
        else {
            if (layers.empty()) error(it->location, "unmatched wrap");
            layers.back().after = patch.code;
            layers.back().joins_next = patch.kind == op::Continue;
        }
        return;
    }
    if (!c.directives.insert(begin).second)
        error(it->location, "duplicate directive");
    if (patch.kind == op::Include)
        c.public_includes.insert(begin);
    c.replace(begin, it->end, patch.code);
}
// Retained function bodies and implementation-only sections are source slices.
// Materialize their block boundaries from the same wraps as structured declarations.
void bind_wraps(BindingData &c) {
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
    for (const auto &block : c.blocks) {
        auto pos = block.begin;
        if (!c.wraps.contains(pos))
            error(block.location, "annotation needs a subject or a block processor");
        const auto &wrap = c.wraps.at(pos);
        c.replace(block.open, block.open+1, lines(wrap.before));
        c.replace(block.close, block.close+1, lines(wrap.after));
    }
}
void expand(SourceContext &c, cova::detail::SyntaxTree *snapshot) {
    if (!snapshot && c.tags.empty())
        return;
    cova::Snapshot project;
    if (!snapshot)
        project.sources->add(c.syntax.source);
    auto &tree = project.syntax.emplace_back();
    Projection projection{tree, {}, {}};
    for (const auto &s : c.subjects)
        projection.subjects.emplace(ts_node_start_byte(s.node), 0);
    // Standalone directives are targets themselves, not modifiers of the next declaration.
    using Role = cova::detail::AnnotationRole;
    const auto processors = cova::detail::processorList();
    vector<Role> roles;
    roles.reserve(c.tags.size());
    std::set<uint32_t> standalone;
    vector<Node> targets(c.tags.size());
    for (auto tag : c.tags) {
        auto name = c.name(tag);
        auto role = Role::Attribute;
        for (const auto &processor : processors) {
            role = processor.role(name);
            if (role != Role::Attribute) break;
        }
        roles.push_back(role);
        if (role == Role::Standalone) {
            standalone.insert(ts_node_start_byte(tag));
            projection.subjects.emplace(ts_node_start_byte(tag), 0);
        }
    }
    for (size_t i = 0; i < c.tags.size(); ++i) {
        auto n = target(c.tags[i], standalone);
        targets[i] = n;
        // A private using-declaration is an implementation import, not a metadata subject.
        if (roles[i] == Role::Implementation && !ts_node_is_null(n) &&
            ts_node_symbol(n) == symbol("using_declaration"))
            projection.subjects.emplace(ts_node_start_byte(n), 0);
    }
    auto cursor = ts_tree_cursor_new(c.syntax.root());
    projection.visit(cursor);
    ts_tree_cursor_delete(&cursor);
    std::map<uint32_t, Attachment *> subjects;
    for (auto &s : c.subjects)
        subjects.emplace(ts_node_start_byte(s.node), &s);
    for (size_t i = 0; i < c.tags.size(); ++i) {
        auto tag = c.tags[i];
        auto n = targets[i];
        c.annotations.push_back({ts_node_start_byte(tag), ts_node_end_byte(tag),
                                 ts_node_is_null(n) ? UINT32_MAX : ts_node_start_byte(n),
                                 ts_node_is_null(n) ? 0u : ts_node_end_byte(n), c.syntax.where(tag)});
        auto found = ts_node_is_null(n) ? subjects.end() : subjects.find(ts_node_start_byte(n));
        auto role = roles[i];
        const auto pos = c.annotations.back().target;
        auto projected = projection.subjects.find(pos);
        if (projected != projection.subjects.end())
            tree.nodes.at(tree.tags.at(i) - 1).target = projected->second;
        if (role == Role::Implementation && !ts_node_is_null(n)) {
            // Private output is only meaningful at file or namespace scope.
            for (auto parent = ts_node_parent(n); !ts_node_is_null(parent); parent = ts_node_parent(parent))
                if (ts_node_symbol(parent) == symbol("field_declaration_list") ||
                    ts_node_symbol(parent) == symbol("compound_statement"))
                    error(c.syntax.where(tag), "visibility blocks require file or namespace scope");
            c.implementation_scopes.insert(pos);
        }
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
    for (auto &item : c.subjects) {
        if (ts_node_symbol(item.node) != symbol("annotation_block")) continue;
        auto pos = ts_node_start_byte(item.node);
        if (c.implementation_scopes.contains(pos)) continue;
        auto body = field(item.node, "body");
        c.blocks.push_back({pos, ts_node_start_byte(body), ts_node_end_byte(body)-1, c.syntax.where(item.node)});
    }
    if (snapshot) {
        *snapshot = std::move(tree);
    } else {
        cova::Context ctx(c.syntax.file, project);
        try {
            for (const auto &entry : processors)
                if (!entry.source) entry.invoke(ctx);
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
    for (const auto &tag : c.annotations) c.replace(tag.begin, tag.end, "");
}

void finish_bindings(BindingData &c) {
    bind_wraps(c);
    for (const auto &tag : c.annotations)
        if (!c.directives.contains(tag.begin))
            c.replace(tag.begin, tag.end, "");
}
} // namespace covac::cst
