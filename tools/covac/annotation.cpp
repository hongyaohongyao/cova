#include "project.hpp"
#include <algorithm>
#include <charconv>
#include <iostream>

namespace covac {
namespace {
// Indices survive the vector reallocations caused by addMember and addUnit.
using Targets = vector<std::pair<size_t, size_t>>;
void insert_cpp(Project& p, const Targets& targets, const Patch& patch, const string& origin) {
    const auto& key = patch.owner;
    if (key.size() < 2) error(origin, "missing C++ insertion position");
    size_t id = 0;
    const auto* end = key.data() + key.size();
    const auto result = std::from_chars(key.data() + 1, end, id);
    if (result.ec != std::errc{} || result.ptr != end || id == 0 || id >= targets.size())
        error(origin, "invalid C++ insertion target");
    const auto [i, j] = targets[id];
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
        string origin, bundle;
        if (i < p.registry.processors.size()) {
            origin = p.registry.processors[i].label();
            if (opt.named_bundle) bundle = named_entry;
        } else {
            const auto& file = opt.processors.at(i - p.registry.processors.size());
            origin = file.generic_string();
            if (opt.processor_bundles)
                bundle = "processor-units/" + file.lexically_relative(opt.processor_root).generic_string();
        }
        if (!bundle.empty()) p.bundles.try_emplace(bundle);
        for (const auto& patch : results[i]) {
            if (patch.kind == 'I') {
                insert_cpp(p, targets, patch, origin);
            } else if (patch.kind == 'U') {
                const auto& name = patch.owner;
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
                const auto it = p.named.find(patch.owner);
                if (it == p.named.end() ||
                    (patch.kind == 'M' && !record(p.decls[it->second].kind)) ||
                    (patch.kind == 'D' && !record(p.decls[it->second].kind) &&
                     p.decls[it->second].kind != "alias")) {
                    const string kind = patch.kind == 'M' ? "member" : "declaration";
                    error(origin, "unknown " + kind + " target " + patch.owner);
                }
                auto& type = p.decls[it->second];
                // Copy the namespace before parse() can append to p.decls.
                if (patch.kind == 'M')
                    parse_source(p, type.unit, patch.code, origin, Input::generated, {}, patch.owner);
                else
                    parse_source(p, type.unit, patch.code, origin, Input::generated, type.ns);
            }
        }
    }
}
} // namespace

void annotate(Project& p, const Project& host, const Options& opt) {
    // The registration program and the processor program share private headers.
    auto host_includes = opt.annotation_includes;
    host_includes.insert(host_includes.end(), opt.includes.begin(), opt.includes.end());
    if (opt.named_bundle) p.bundles.try_emplace(named_entry);
    if ((!host.decls.empty() || !opt.processors.empty()) && !opt.allow_annotations)
        error(host.decls.empty() ? opt.processors.front().string() : host.decls.front().origin(),
              "host definitions execute native code; use --allow-annotations for trusted projects");
    if (!host.decls.empty()) p.registry = register_host(host, opt, host_includes);

    // Built-in layout processor. Keep both pragmas attached to the same
    // definition even when the dependency planner reorders declarations.
    auto pack=[](auto&& self, Decl& d)->void {
        std::erase_if(d.attrs,[&](const Attribute& a) {
            if (a.name!="Pack") return false;
            const std::set<string> sizes{"1","2","4","8","16"};
            if (!record(d.kind) || !sizes.contains(a.args))
                error(a.origin,"#Pack requires a record and a power of two from 1 to 16");
            d.inserts.before.push_back("#pragma pack(push, "+a.args+")");
            d.inserts.after.push_back("#pragma pack(pop)");
            return true;
        });
        for(auto& m:d.members) self(self,m);
    };
    for(auto& d:p.decls) pack(pack,d);
    // Assign stable source handles and validate each annotated declaration.
    bool has_annotations = false;
    Targets targets(1); // Reserve zero for SDK objects with no source declaration.
    auto bind = [&](Decl& d, size_t i, size_t j) {
        d.source_id = targets.size();
        targets.emplace_back(i, j);
        for (const auto& a : d.attrs) {
            if (!opt.allow_annotations)
                error(a.origin, "annotations execute native host code; use --allow-annotations for "
                                "trusted projects");
            if (!record(d.kind) && d.kind != "alias" && d.kind != "field" &&
                d.kind != "method" && d.kind != "function")
                error(a.origin, "unsupported annotation target " + d.kind);
            has_annotations = true;
        }
    };
    for (size_t i = 0; i < p.decls.size(); ++i) {
        auto& d = p.decls[i];
        bind(d, i, string::npos);
        for (size_t j = 0; j < d.members.size(); ++j) bind(d.members[j], i, j);
    }

    // The host compiler also checks argument expressions when no processor consumes them.
    if (!has_annotations && p.registry.processors.empty() && opt.processors.empty()) return;
    const auto results = run_processors(p, opt, host_includes);
    merge_processor_outputs(p, opt, results, targets);
    // Generated declarations take part in final dependency analysis only.
    if (!results.empty()) p.resolve_types();
    if (!results.empty()) std::cout << "Executed " << results.size() << " processor(s)\n";
}
} // namespace covac
