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
void materialize(SourceState &state) {
    auto &[c, p, unit, first, offset, buffer, file, input, ns, owner] = state;
    const string edited = c.apply();
    SubjectBuilder lower(c, edited, p, unit, buffer, offset, input);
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


void build_source(SourceState &s) {
    auto &project = s.project;
    s.context.collect(s.context.syntax.root());
    const bool snapshot = s.input == Input::business && project.deferred;
    expand(s.context, snapshot ? &project.syntax_snapshots.emplace_back() : nullptr);
    materialize(s);
    if (s.context.ordered_snapshot)
        project.units[s.unit].ordered = true;
    project.index_types(s.first);
}
// The snapshot is built from business files in unit order. Generated fragments
// are appended only after syntax edits have been applied.
void rebuild_unit(Project &p, size_t unit, const vector<Patch> &edits) {
    auto &c = *p.trees.at(unit);
    c.edits.clear();
    for (const auto &patch : edits)
        apply_patch(c, patch_offset(patch), patch);
    finish_bindings(c);
    p.units[unit] = Unit{p.units[unit].rel, {}, {}};
    Name ns;
    string owner;
    SourceState state{c, p, unit, p.decls.size(), 0, unit, c.syntax.file, Input::business, ns, owner};
    materialize(state);
}

void refresh_units(Project &p, const SyntaxEdits &edits) {
    if (edits.rbegin()->first >= p.trees.size()) throw std::out_of_range("invalid syntax file");
    auto original = std::move(p.decls);
    p.decls.clear();
    p.decls.reserve(original.size());
    p.namespaces.clear();
    p.named.clear();
    size_t cursor = 0;
    for (size_t u = 0; u < p.trees.size(); ++u) {
        const size_t start = cursor;
        while (cursor < original.size() && original[cursor].unit == u) ++cursor;
        const size_t first = p.decls.size();
        if (auto it = edits.find(u); it != edits.end()) {
            rebuild_unit(p, u, it->second);
        } else {
            // Imports store absolute declaration positions. Earlier edits can
            // change the number of preceding directives even for an unchanged file.
            for (auto *list : {&p.units[u].imports, &p.units[u].private_imports})
                for (auto &imp : *list)
                    if (imp.before != string::npos) imp.before = first + (imp.before - start);
            for (size_t i = start; i < cursor; ++i)
                p.decls.push_back(std::move(original[i]));
        }
        p.index_types(first);
    }
}
} // namespace

void apply_syntax_edits(Project &p, const SyntaxEdits &edits) {
    if (!edits.empty()) refresh_units(p, edits);
    p.trees.clear();
    p.syntax_snapshots.clear();
}

void parse_source(Project &p, size_t unit, const string &source, const string &file, Input input, Name ns,
                  const string &owner) {
    // Parse generated members in class context, including access labels and constructors.
    const string prefix = owner.empty() ? "" : "struct CovaGenerated {\n";
    const string wrapped = owner.empty() ? "" : prefix + source + "\n};";
    auto tree = std::make_shared<SourceContext>(owner.empty() ? source : wrapped, file);
    if (input == Input::business && p.deferred)
        p.trees.push_back(tree);
    auto &c = *tree;
    p.sources.push_back(source);
    SourceState state{c, p, unit, p.decls.size(), prefix.size(), p.sources.size() - 1, file, input, ns, owner};
    build_source(state);
}
} // namespace covac
