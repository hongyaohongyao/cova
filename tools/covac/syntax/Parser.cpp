#include "SubjectBuilder.hpp"

namespace covac {
using namespace cst;
using namespace syntax;
namespace {
struct SourceState {
    SourceContext &context;
    Project &project;
    size_t unit, first, offset, buffer;
    const string &file;
    Input input;
    const Name &ns;
    const string &owner;
};
void extract_subjects(SourceState &state) {
    auto &[c, p, unit, first, offset, buffer, file, input, ns, owner] = state;
    c.document.order(file);
    SubjectBuilder lower(c, p, unit, buffer, offset, input);
    for (auto &subject : c.subjects) {
        for (auto tag : subject.attributes) {
            if (input == Input::generated)
                error(c.syntax.where(tag), "processors may not introduce new annotations");
            lower.attached[ts_node_start_byte(subject.node)].push_back(tag);
        }
    }
    Syntax root{c.syntax.root()};
    if (owner.empty())
        lower.visit(root, ns, {}, nullptr);
    else {
        auto &cls = p.decls.at(p.named.at(owner));
        lower.visit(root.child().get("body"), cls.ns, Name{}.child(cls.name), &cls);
    }
    if (!lower.attached.empty())
        error(file, "unsupported annotation target");
}


// Bind processor results in source order without replacing the indexed subjects.
void bind_subject(Decl &d, BindingData &c, Unit &unit, bool member) {
    for (auto block = d.parent_block; block; block = block->parent_block) {
        unit.ordered = true;
        if (auto it = c.wraps.find(block->source_begin); it != c.wraps.end())
            block->wrap = it->second;
    }
    if (auto it = c.wraps.find(d.anchor); it != c.wraps.end()) {
        d.wrap = std::move(it->second);
        c.wraps.erase(it);
        unit.ordered |= d.wrap.joins_next || c.ordered_snapshot;
    }
    if (d.kind == Kind::PendingDirective) {
        d.kind = Kind::Skip;
        if (!c.directives.contains(d.anchor)) return;
        if (c.public_includes.contains(d.anchor) && d.wrap.before.empty() &&
            !member && d.ns.empty() && !unit.ordered)
            unit.includes.push_back({{}, d.declaration, true});
        else {
            d.kind = Kind::Directive;
            unit.ordered = true;
        }
    } else if (d.kind == Kind::PrivateSection) {
        if (d.parent_block || !d.wrap.before.empty()) {
            d.kind = Kind::Local;
            d.definition.kind = Decl::Definition::Kind::internal;
        } else {
            unit.implementation_preamble.push_back({d.ns, d.declaration, d.raw_section});
            d.kind = Kind::Skip;
        }
    }
    for (auto &child : d.members)
        bind_subject(child, c, unit, true);
}
void bind_unit(Project &p, size_t u, BindingData &c, size_t first) {
    auto &unit = p.units[u];
    for (size_t i = first; i < p.decls.size() && p.decls[i].unit == u; ++i)
        bind_subject(p.decls[i], c, unit, false);
    // Bodies, templates and private sections retain their original source slices.
    // Only materialize wraps that were not consumed by a projected declaration
    // or by the explicit block delimiters in bind_wraps.
    for (const auto &block : c.blocks) c.wraps.erase(block.begin);
    const auto previous = c.document.edits.size();
    for (const auto &tag : c.annotations) {
        if (c.wraps.empty()) break;
        auto wrap = c.wraps.extract(tag.target);
        if (!wrap) continue;
        for (const auto &line : wrap.mapped().before)
            if (!line.empty()) c.replace(tag.target, tag.target, "\n" + line + "\n");
        for (const auto &line : wrap.mapped().after)
            if (!line.empty()) c.replace(tag.target_end, tag.target_end, "\n" + line + "\n");
    }
    if (previous != c.document.edits.size()) c.document.order(c.file);
    std::stable_sort(unit.includes.begin(), unit.includes.end(), [](const auto &a, const auto &b) {
        return a.range.begin < b.range.begin;
    });
}
void build_source(SourceState &s) {
    auto &p = s.project;
    auto &unit = p.units[s.unit];
    s.context.collect(s.context.syntax.root());
    const bool snapshot = s.input == Input::business && p.deferred;
    expand(s.context, snapshot ? &p.syntax_snapshots.emplace_back() : nullptr);
    const bool ordered = unit.ordered;
    extract_subjects(s);
    if (!snapshot && s.owner.empty()) {
        unit.ordered = ordered;
        bind_unit(p, s.unit, s.context, s.first);
    }
    unit.ordered |= s.context.ordered_snapshot;
    if (s.input == Input::generated) p.index_types(s.first);
}
} // namespace

void apply_syntax_edits(Project &p, const SyntaxEdits &edits) {
    if (!edits.empty() && edits.rbegin()->first >= p.bindings.size())
        throw std::out_of_range("invalid syntax file");
    size_t first = 0;
    for (size_t u = 0; u < p.bindings.size(); ++u) {
        auto &c = p.bindings[u];
        if (auto it = edits.find(u); it != edits.end()) {
            c.document.edits.clear();
            for (const auto &patch : it->second)
                apply_patch(c, patch_offset(patch), patch);
            finish_bindings(c);
            c.document.order(c.file);
        }
        while (first < p.decls.size() && p.decls[first].unit < u) ++first;
        p.units[u].ordered = false;
        bind_unit(p, u, c, first);
    }
    p.bindings.clear();
    p.syntax_snapshots.clear();
}

void parse_source(Project &p, size_t unit, const string &source, const string &file, Input input, Name ns,
                  const string &owner) {
    // Parse generated members in class context, including access labels and constructors.
    const string prefix = owner.empty() ? "" : "struct CovaGenerated {\n";
    const string wrapped = owner.empty() ? "" : prefix + source + "\n};";
    auto &document = p.sources.emplace_back();
    document.source = owner.empty() ? source : wrapped;
    SourceContext c(document, file);
    SourceState state{c, p, unit, p.decls.size(), prefix.size(), p.sources.size() - 1, file, input, ns, owner};
    build_source(state);
    if (input == Input::business && p.deferred)
        p.bindings.emplace_back(std::move(c));
}
} // namespace covac
