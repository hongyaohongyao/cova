#include "Compiler.hpp"
#include <algorithm>
#include <charconv>
#include <iostream>

namespace covac {
namespace {
// Indices survive the vector reallocations caused by addMember and addUnit.
// Keep source-order within each processor. Group zero is reserved for
// built-ins. Both built-in and project syntax operations follow the same route.
SyntaxEdits take_syntax_edits(vector<vector<Patch>> &groups) {
    SyntaxEdits edits;
    for (auto &group : groups) {
        auto keep = group.begin();
        for (auto it = group.begin(); it != group.end(); ++it) {
            if (op::syntax(it->kind)) {
                const auto file = std::stoul(it->target);
                edits[file].push_back(std::move(*it));
            } else {
                if (keep != it) *keep = std::move(*it);
                ++keep;
            }
        }
        group.erase(keep, group.end());
    }
    if (!groups.front().empty())
        throw std::logic_error("unexpected declaration from a built-in syntax processor");
    groups.erase(groups.begin());
    return edits;
}

using Targets = vector<std::pair<size_t, size_t>>;
void insert_cpp(Project& p, const Targets& targets, const Patch& patch, const string& origin) {
    const auto& key = patch.target;
    if (key.size() < 2) error(origin, "missing C++ insertion position");
    size_t id = 0;
    const auto* end = key.data() + key.size();
    const auto result = std::from_chars(key.data() + 1, end, id);
    if (result.ec != std::errc{} || result.ptr != end || id == 0 || id >= targets.size())
        error(origin, "invalid C++ insertion target");
    const auto [i, j] = targets[id];
    if (i == string::npos) error(origin, "source subject disappeared during projection");
    auto& top = p.decls.at(i);
    auto& d = j == string::npos ? top : top.members.at(j);
    if ((key.front() == 'S' || key.front() == 'E') && !record(d.kind) && d.body_offset == string::npos)
        error(origin, d.origin() + ": no body for " + d.name);
    switch (key.front()) {
    case 'B': d.inserts.before.push_back(patch.code); break;
    case 'A': d.inserts.after.push_back(patch.code); break;
    case 'S': d.inserts.start.push_back(patch.code); break;
    case 'E': d.inserts.end.push_back(patch.code); break;
    default: error(origin, "invalid C++ insertion position");
    }
}

void merge_processor_outputs(Project& p, const Options& opt, const vector<vector<Patch>>& results,
                             const Targets& targets) {
    std::set<string> units;
    for (const auto& unit : p.units) units.insert(unit.rel);
    for (size_t i = 0; i < results.size(); ++i) {
        const auto& file = opt.processors.at(i);
        const auto origin = file.generic_string();
        string bundle;
        const auto relative = file.lexically_relative(opt.processor_root);
        if (opt.processor_bundles && !relative.empty() && *relative.begin() != "..")
            bundle = "processor-units/" + relative.generic_string();
        else if (opt.named_bundle)
            bundle = named_entry;
        if (!bundle.empty()) p.bundles.try_emplace(bundle);
        for (const auto& patch : results[i]) {
            if (patch.kind == op::Insert) {
                insert_cpp(p, targets, patch, origin);
            } else if (patch.kind == op::Unit) {
                const auto& name = patch.target;
                const fs::path stem(name);
                if (name.empty() || name.starts_with("detail/") || name.ends_with(".fwd") ||
                    name.ends_with(".cova") || name.ends_with(".cpp") || name.ends_with(".hpp") ||
                    name.find_first_of("\n\r<>\"\\:") != string::npos || name.find('\0') != string::npos ||
                    stem.has_root_path() || !stem.has_filename() || stem.generic_string() != name ||
                    std::any_of(stem.begin(), stem.end(), [](const auto& c) { return c == "." || c == ".."; }))
                    error(origin, "invalid unit path '" + name + "'; use a relative stem such as game/Batch");
                if (!units.insert(name).second)
                    error(origin, "duplicate unit '" + name + "'; choose a unique output path");
                p.units.push_back({name, {}, {}});
                parse_source(p, p.units.size() - 1, patch.code, origin + " [" + name + ".cova]", Input::generated);
                if (!bundle.empty()) p.bundles[bundle].push_back(name);
            } else {
                const auto it = p.named.find(patch.target);
                if (it == p.named.end() ||
                    (patch.kind == op::Member && !record(p.decls[it->second].kind)) ||
                    (patch.kind == op::Declaration && !record(p.decls[it->second].kind) &&
                     p.decls[it->second].kind != Kind::Alias)) {
                    const string kind = patch.kind == op::Member ? "member" : "declaration";
                    error(origin, "unknown " + kind + " target " + patch.target);
                }
                auto& type = p.decls[it->second];
                // Copy the namespace before parse_source() can append to p.decls.
                if (patch.kind == op::Member)
                    parse_source(p, type.unit, patch.code, origin, Input::generated, {}, patch.target);
                else
                    parse_source(p, type.unit, patch.code, origin, Input::generated, type.ns);
            }
        }
    }
}
} // namespace

void annotate(Project& p, const Options& opt) {
    auto host_includes = opt.annotation_includes;
    host_includes.insert(host_includes.end(), opt.includes.begin(), opt.includes.end());
    if (opt.named_bundle) p.bundles.try_emplace(named_entry);
    if (!opt.processors.empty() && !opt.allow_annotations)
        error(opt.processors.front().string(), "processors execute native code; use --allow-annotations for trusted projects");

    // Assign stable source handles and validate each annotated declaration.
    Targets targets(1); // Reserve zero for SDK objects with no source declaration.
    // Empty scopes and generated directives can change ordinal positions.
    // Keep SDK handles tied to original CST coordinates across projections.
    std::map<std::pair<size_t, size_t>, size_t> handles;
    auto bind = [&](Decl& d, size_t i, size_t j) {
        if (d.kind == Kind::Directive) return;
        if (record(d.kind) || d.kind == Kind::Alias || d.kind == Kind::Function ||
            d.kind == Kind::Method || d.kind == Kind::Field) {
            auto key = std::make_pair(d.source_file_id, d.source_begin);
            auto [it, added] = handles.try_emplace(key, targets.size());
            if (added) targets.emplace_back(i, j);
            else targets.at(it->second) = {i, j};
            d.source_id = it->second;
        }
        for (const auto& a : d.attrs) {
            if (!opt.allow_annotations)
                error(a.origin, "annotations execute native host code; use --allow-annotations for "
                                "trusted projects");
            if (!record(d.kind) && d.kind != Kind::Alias && d.kind != Kind::Field &&
                d.kind != Kind::Method && d.kind != Kind::Function)
                error(a.origin, "unsupported annotation target " + spelling(d.kind));
        }
    };
    auto index_snapshot = [&] {
        std::fill(targets.begin(), targets.end(), std::make_pair(string::npos, string::npos));
        for (size_t i = 0; i < p.decls.size(); ++i) {
            auto& d = p.decls[i];
            bind(d, i, string::npos);
            for (size_t j = 0; j < d.members.size(); ++j) bind(d.members[j], i, j);
        }
    };
    index_snapshot();

    // The host compiler also checks argument expressions when no processor consumes them.
    if (!p.deferred) return;
    size_t executed = 0;
    auto results = run_processors(p, opt, host_includes, executed);
    apply_syntax_edits(p, take_syntax_edits(results));
    index_snapshot();
    merge_processor_outputs(p, opt, results, targets);
    // Generated declarations take part in final dependency analysis only.
    if (executed) std::cout << "Executed " << executed << " processor(s)\n";
}
} // namespace covac
